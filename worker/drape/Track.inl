// Numerical constraints are compiled once per skeleton. No sampled animation,
// character model file, scene or external application is needed at playback.
using Triangle=std::array<int,3>;
struct Profile {
    vector<Vertex> cloth,legs;
    vector<Triangle> panels,cloud;
    vector<std::array<int,2>> connections;
    vector<int> ids,root,tip;
    Profile(int model,int count){
        HMODULE module=GetModuleHandleW(nullptr);
        auto resource=FindResourceW(module,MAKEINTRESOURCEW(1000+model),MAKEINTRESOURCEW(10));
        if(!resource)throw std::runtime_error("Missing dynamics profile");
        const auto bytes=SizeofResource(module,resource);
        auto data=static_cast<const unsigned char*>(LockResource(LoadResource(module,resource)));
        int h[8];
        if(!data||bytes<sizeof(h))throw std::runtime_error("Missing dynamics data");
        std::memcpy(h,data,sizeof(h));
        const auto end=data+bytes;
        data+=sizeof(h);
        if(std::memcmp(h,"WDP1",4)||h[1]!=model||h[2]!=count)throw std::runtime_error("Profile/rig mismatch");
        auto read=[&](void* ptr,size_t n){
            if(n>size_t(end-data))throw std::runtime_error("Invalid profile data");
            if(n)std::memcpy(ptr,data,n);
            data+=n;
        };
        auto vertices=[&](vector<Vertex>& dest,int size,bool normals){
            dest.resize(size);
            for(auto& v:dest){
                read(&v.pos,sizeof(V3));
                if(normals)read(&v.normal,sizeof(V3));
            }
            for(auto& v:dest)read(&v.bone,sizeof(v.bone));
            for(auto& v:dest)read(&v.weight,sizeof(v.weight));
        };
        vertices(cloth,h[3],false);
        vertices(legs,h[6],true);
        panels.resize(h[4]);connections.resize(h[5]);cloud.resize(h[7]);
        read(panels.data(),panels.size()*sizeof(Triangle));
        read(connections.data(),connections.size()*sizeof(connections[0]));
        read(cloud.data(),cloud.size()*sizeof(Triangle));
        if(data!=end)throw std::runtime_error("Profile length mismatch");
        for(int i=sdf::chain_ranges[model];i<sdf::chain_ranges[model+1];++i){
            const auto& chain=sdf::skirt_chains[i];
            if(chain.parent_chain>=0)continue;
            root.push_back(int(ids.size()));
            for(int k=chain.bone_start;k<chain.bone_end;++k)ids.push_back(sdf::skirt_cbones[k].bone);
            tip.push_back(int(ids.size())-1);
        }
    }
    bool fitted()const{return !panels.empty()&&!ids.empty();}
};

// Build skinning transforms in each actor's own bind axes, with the stage
// translation retained. The peer is converted into those axes exactly once.
struct Motion {
    const Profile& profile;
    int id,count,frames,hip;
    Q toStage;
    const int* legs;
    const short* parent;
    vector<Skinning> skin;
    vector<V3> bind;
    vector<Q> restQ,incoming;
    Motion(const Profile& p,const Model& model,const wuwa_live_dance::Clip& clip,
           const wuwa_live_dance::SkirtBake& baseline,const n::choreography::Frame& stage,
           int side,int first,int size)
        :profile(p),id(model.id),count(model.rig.count),frames(size),hip(model.rig.index[2]),
         toStage(stage.world[side].rotation),legs(model.rig.index.data()+16),
         parent(fabric_parents+fabric_starts[id]),skin(size_t(size)*count),
         bind(count),restQ(count),incoming(size_t(size)*p.ids.size()){
        vector<Transform> world(count);
        wuwa_live_dance::LiveFabric::component(model.base.data(),world.data(),id,count);
        for(int i=0;i<count;++i){bind[i]=world[i].position;restQ[i]=unit(world[i].rotation);}
        auto local=model.base;
        auto f=stage;
        for(int t=0;t<size;++t){
            f.time=float(first+t)/60.f;
            local=model.base;
            if(!clip.apply(f,side,local.data(),count))throw std::runtime_error("Invalid stage sample");
            for(size_t j=0;j<p.ids.size();++j)incoming[t*p.ids.size()+j]=local[p.ids[j]].rotation;
            for(size_t j=0;j<baseline.bones.size();++j)
                local[baseline.bones[j]].rotation=baseline.values[(first+t)*baseline.bones.size()+j];
            wuwa_live_dance::LiveFabric::component(local.data(),world.data(),id,count);
            for(int i=0;i<count;++i){
                auto& a=skin[t*count+i];
                a.rot=unit(world[i].rotation*inverse(restQ[i]));
                a.translation=world[i].position-rotate(a.rot,bind[i]);
            }
        }
    }
    V3 point(int t,int i)const{
        const auto& s=skin[t*count+i];
        return rotate(s.rot,bind[i])+s.translation;
    }
};
struct SolveData {
    const Profile& profile;
    const Motion& own;
    const Motion* other;
    const int model,peer,frames,rig,width,chains;
    const bool stage;
    const vector<int>& ids;
    const short* parent;
    vector<int> lookup;
    const vector<V3>& bind;
    const vector<Q>& restQ;
    vector<Q> start,guide;
    Body neutral;
    vector<Frame> frame;
    const vector<Skinning>& skin;
    vector<Sample> samples;
    vector<int> active;
    const vector<int>& root;
    const vector<int>& tip;
    const Q fromPeer;
    SolveData(const Motion& a,const Motion* b)
        :profile(a.profile),own(a),other(b),model(a.id),peer(b?b->id:-1),frames(a.frames),rig(a.count),
         width(int(profile.ids.size())),chains(int(profile.root.size())),stage(!b),
         ids(profile.ids),parent(a.parent),lookup(rig,-1),bind(a.bind),restQ(a.restQ),
         start(size_t(frames)*width),frame(frames),skin(a.skin),root(profile.root),tip(profile.tip),
         fromPeer(b?unit(inverse(a.toStage)*b->toStage):Q{}){
        for(int i=0;i<width;++i)lookup[ids[i]]=i;
        vector<Transform> world(b?std::max(a.count,b->count):a.count);
        Joint j[8];
        for(int k=0;k<8;++k)j[k]={bind[a.legs[k]],restQ[a.legs[k]]};
        neutral.build(model,a.legs,j,world);
        for(int f=0;f<frames;++f){
            auto& row=frame[f];
            row.hip=a.point(f,a.hip);
            row.inverseHip=inverse(skin[f*rig+a.hip].rot);
            row.up=rotate(row.inverseHip,{0,0,1});
            auto body=[&](Body& target,const Motion& src,Q axesToMine){
                for(int k=0;k<8;++k){
                    int bone=src.legs[k];
                    auto r=src.skin[f*src.count+bone].rot*src.restQ[bone];
                    j[k]={rotate(row.inverseHip,rotate(axesToMine,src.point(f,bone))-row.hip),
                          unit(row.inverseHip*axesToMine*r)};
                }
                target.build(src.id,src.legs,j,world);
            };
            body(row.own,a,Q{});
            if(b)body(row.peer,*b,fromPeer);
            for(int i=0;i<width;++i)start[f*width+i]=unit(row.inverseHip*skin[f*rig+ids[i]].rot);
        }
        loadSamples(neutral);
        guide=start;
    }
