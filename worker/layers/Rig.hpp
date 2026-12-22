#pragma once
#include "../drape/Solver.hpp"
#include <memory>
#include <span>
#include <spanstream>
namespace layers {
using namespace drape;
namespace cloth=wuwa_live_cloth;
namespace piao=wuwa_live_piao;
namespace dance=wuwa_live_dance;
using Stage=n::choreography::Frame;
using Track=dance::SkirtBake;
using Caps=std::array<cloth::TaperedCapsule,cloth::kFittedCapsulesPerModel>;
enum Kind {Fixed,Hair,Sleeve,Torso,Foot,Head,Branch,Skirt,Trunk,Skull,Arm,Leg};
// WFC2 and the original body solver contain the same ordered columns.
// WFC3 appends previously unbaked weighted chains, starting at the authored
// local rotations. Copy backwards so the source and destination can overlap.
inline void addAttachments(dance::Clip& clip){
    for(int side=0;side<clip.sides();++side){
        auto& track=clip.fabric[side];
        auto bones=clip.fabric_bones(side,true);
        const size_t old=track.bones.size(),width=bones.size();
        if(old==width)continue;
        track.values.resize(clip.frames*width);
        for(int f=clip.frames-1;f>=0;--f){
            auto* row=track.values.data()+f*width;
            std::memmove(row,track.values.data()+f*old,old*sizeof(Q));
            for(size_t k=old;k<width;++k){
                const auto* q=clip.parts[side].at(f)+3+4*bones[k];
                row[k]={q[0],q[1],q[2],q[3]};
            }
        }
        track.bones=std::move(bones);
    }
}
struct SamplePoint{
    V3 rest;
    uint16_t bone[4];
    float weight[4];
    int kind;
};
struct Mesh {
    vector<int> kind;
    vector<SamplePoint> samples;
    vector<std::array<int,2>> edges;
    vector<Triangle> triangles;
    Mesh(const fs::path& folder,int id,int count,bool audit=false){
#ifdef WLSF_EMBED
        (void)folder;
        const auto module=GetModuleHandleW(nullptr);
        auto resource=FindResourceW(module,MAKEINTRESOURCEW((audit?3000:2000)+id),MAKEINTRESOURCEW(10));
        if(!resource)throw std::runtime_error("Missing layer profile");
        auto bytes=SizeofResource(module,resource);
        const auto data=static_cast<const char*>(LockResource(LoadResource(module,resource)));
        if(!data)throw std::runtime_error("Missing layer data");
        std::ispanstream file{std::span<const char>(data,bytes)};
#else
        std::ifstream file(folder/(std::to_string(id)+".bin"),std::ios::binary);
#endif
        int h[5]{};
        if(!file.read(reinterpret_cast<char*>(h),sizeof(h))||std::memcmp(h,audit?"WLQA":"WLSF",4)
           ||h[1]!=id||h[2]!=count||h[3]<0||h[4]<0)
            throw std::runtime_error("Layer profile mismatch: "+std::to_string(id));
        auto read=[&](auto& part,int size){
            part.resize(size);
            if(!file.read(reinterpret_cast<char*>(part.data()),size*sizeof(part[0])))
                throw std::runtime_error("Layer profile truncated");
        };
        if(!audit)read(kind,count);
        const int nv=h[3];
        samples.resize(nv);
        for(int k=0;k<4;++k)for(auto& v:samples){
            auto get=[&](auto& value){file.read(reinterpret_cast<char*>(&value),sizeof(value));};
            switch(k){
                case 0:get(v.rest);break;
                case 1:get(v.bone);break;
                case 2:get(v.weight);break;
                case 3:get(v.kind);break;
            }
        }
        if(audit)read(triangles,h[4]);else read(edges,h[4]);
        if(file.peek()!=EOF)throw std::runtime_error("Layer profile length");
    }
};
inline float separation(const cloth::TaperedCapsule& cap,V3 p,V3& normal){
    V3 v=p-cap.a;
    const float u=std::clamp(dot(v,cap.ab)*cap.inv_l2,0.f,1.f);
    V3 radial=v-cap.ab*u;
    float r=length(radial);
    if(r<1.e-5f){normal={};return -cap.ra;}
    normal=radial*(1.f/r);
    return r-(cap.ra+(cap.rb-cap.ra)*u);
}
struct Link {
    int bone,slot,kind;
    V3 tip;
    float depth,weight,limit;
};
struct JointWeight {int link;float amount;};
struct Support {
    std::array<float,cloth::kFittedCapsulesPerModel> clearance{};
    float legLimit;
    V3 radial{};
    vector<JointWeight> joints;
};
struct Garment {
    const Model& model;
    const short* parents;
    int count,offset;
    Mesh mesh;
    vector<Transform> rest;
    Caps reference{};
    std::array<bool,512> simulated{};
    vector<Link> links;
    vector<int> index;
    vector<Support> influence;
    Garment(const Model& actor,const Track& track,int first,const fs::path& data)
      :model(actor),parents(fabric_parents+fabric_starts[actor.id]),count(actor.rig.count),offset(first),
       mesh(data,actor.id,count),rest(count),index(count,-1){
        const int m=actor.id;
        dance::LiveFabric::component(actor.base.data(),rest.data(),m,count);
        if(cloth::build_capsules(reference.data(),rest.data(),m)!=int(reference.size()))
            throw std::runtime_error("Missing collider set");
        vector<V3> span(count);
        vector<float> depth(count,.5f),branchLength(count);
        for(int k=cloth::fit_node_ranges[m];k<cloth::fit_node_ranges[m+1];++k){
            const auto& node=cloth::fit_nodes[k];
            if(node.group==1)simulated[node.bone]=true;
        }
        const int firstPiao=piao::piao_ranges[m];
        float trains[sdf::ClothState::kMaxPiao]{};
        sdf::long_chain(piao::piao_nodes+firstPiao,piao::piao_ranges[m+1]-firstPiao,trains);
        for(int k=firstPiao;k<piao::piao_ranges[m+1];++k){
            const auto& node=piao::piao_nodes[k];
            if(node.attach_kind==0&&trains[k-firstPiao]>0)simulated[node.bone]=true;
            span[node.bone]={node.tx,node.ty,node.tz};depth[node.bone]=node.depth;
        }
        for(int k=sdf::chain_ranges[m];k<sdf::chain_ranges[m+1];++k){
            const auto& chain=sdf::skirt_chains[k];
            for(int i=chain.bone_start;i<chain.bone_end;++i)
                simulated[sdf::skirt_cbones[i].bone]=true;
            if(chain.parent_chain<0)continue;
            float distance=0.f;
            for(int i=chain.bone_start;i<chain.bone_end;++i)
                distance+=length(actor.base[sdf::skirt_cbones[i].bone].position);
            for(int i=chain.bone_start;i<chain.bone_end;++i){
                const auto& node=sdf::skirt_cbones[i];
                const int b=node.bone;
                span[b]=i+1<chain.bone_end?actor.base[sdf::skirt_cbones[i+1].bone].position:
                    rotate(inverse(rest[b].rotation),rest[b].position-rest[parents[b]].position);
                depth[b]=node.depth;
                branchLength[b]=distance;
            }
        }
        vector<int> child(count,-1);
        vector<bool> added(count);
        for(auto [id,b]:dance::extra_layers)if(id==m){
            child[parents[b]]=b;
            added[b]=true;
        }
        for(auto [id,b]:dance::extra_layers)if(id==m){
            span[b]=child[b]>=0?actor.base[child[b]].position:
                rotate(inverse(rest[b].rotation),rest[b].position-rest[parents[b]].position);
            int before=0,after=0;
            for(int p=parents[b];p>=0&&added[p];p=parents[p])++before;
            for(int p=child[b];p>=0;p=child[p])++after;
            depth[b]=float(before)/float(before+after);
        }
        vector<float> extent(count);
        for(int b=count-1;b>0;--b){
            extent[b]+=length(span[b]);
            if(mesh.kind[b]==mesh.kind[parents[b]])extent[parents[b]]=std::max(extent[parents[b]],extent[b]);
        }
        for(int j=0;j<int(track.bones.size());++j){
            int b=track.bones[j],type=mesh.kind[b];
            // Protect the main panel solution and short rigid attachments.
            if(simulated[b]||!type||type==Skirt||length(span[b])<.7f)continue;
            int root=b;
            while(parents[root]>=0&&mesh.kind[parents[root]]==type)root=parents[root];
            if(type==Head&&sdf::is_rigid_headwear(m,root))continue;
            if(extent[root]<(type==Head&&!added[b]?12.f:5.f))continue;
            float scale=std::clamp(length(span[b])/6.f,.25f,1.f);
            float mobility=scale*(.6f+.4f*depth[b]);
            float anchor=type==Foot?.20f*smooth_weight(depth[b]+.10f):1.f;
            if(added[b])anchor=.28f+.38f*depth[b];
            // Short branches around a fitted panel stay close to their anchor.
            // Long trains need room to separate over their full hanging length.
            else if(type==Branch){
                float freeEnd=smooth_weight((branchLength[b]-35.f)/30.f);
                float rooted=.28f+.38f*depth[b];
                anchor=rooted+(.90f-rooted)*freeEnd;
            }
            else if(type==Hair||type==Head){
                float drop=length(rest[b].position+rotate(rest[b].rotation,span[b])-rest[root].position);
                anchor=.24f+.76f*smooth_weight((drop-3.f)/10.f);
                if(type==Head)anchor*=.18f+.60f*smooth_weight((extent[root]-16.f)/16.f);
            }
            index[b]=int(links.size());
            links.push_back({b,j,type,span[b],depth[b],mobility*anchor,(6.f+10.f*mobility)*radians*anchor});
        }
        // No movable node may drive a primary panel or a mapped body joint.
        for(int b=0;b<count;++b)if(mesh.kind[b]==Skirt)
            for(int i=b;i>0;i=parents[i])if(index[i]>=0)throw std::runtime_error("Skirt ancestor in secondary layer");
        for(int b:actor.rig.index)
            for(int i=b;i>0;i=parents[i])if(index[i]>=0)throw std::runtime_error("Body ancestor in secondary layer");
        Body legs;
        legs.build(m,rest);
        influence.resize(mesh.samples.size());
        for(size_t i=0;i<mesh.samples.size();++i){
            const auto& v=mesh.samples[i];
            auto& s=influence[i];
            s.legLimit=std::min(.7f,nearest(legs,v.rest,1.f).gap-.1f);
            if(v.kind==Leg){
                float nearestCap=1000.f;
                for(const auto& c:reference)if(c.region==5){
                    V3 normal;
                    float d=separation(c,v.rest,normal);
                    if(d<nearestCap){nearestCap=d;s.radial=normal;}
                }
                continue;
            }
            for(int h=0;h<4;++h)if(v.weight[h]>0){
                for(int b=v.bone[h];b>0;b=parents[b]){
                    int j=index[b];
                    if(j<0)continue;
                    auto it=std::find_if(s.joints.begin(),s.joints.end(),[&](auto& item){return item.link==j;});
                    if(it==s.joints.end())s.joints.push_back({j,v.weight[h]});
                    else it->amount+=v.weight[h];
                }
            }
            for(size_t k=0;k<reference.size();++k){
                V3 normal;
                s.clearance[k]=std::min(.45f,separation(reference[k],v.rest,normal)-.12f);
            }
        }
        std::cout<<"model="<<m<<" mobile="<<links.size()<<" samples="<<mesh.samples.size()<<std::endl;
    }
};
inline V3 skin(const SamplePoint& v,const vector<Skinning>& pose){
    V3 p{};
    for(int h=0;h<4;++h)if(v.weight[h]>0){
        const auto& t=pose[v.bone[h]];
        p=p+(rotate(t.rot,v.rest)+t.translation)*v.weight[h];
    }
    return p;
}
struct FramePose {
    vector<Transform> world;
    vector<Skinning> skinning;
    vector<V3> surface;
    Caps caps{};
    Body legs;
    void update(const Garment& g,const Transform* base,const V3* delta){
        world.resize(g.count);skinning.resize(g.count);
        world[0]=base[0];
        for(int i=1;i<g.count;++i){
            const auto& p=world[g.parents[i]];
            auto& t=world[i];
            t.position=p.position+rotate(p.rotation,product(p.scale,base[i].position));
            const int j=g.index[i];
            Q q=base[i].rotation;
            if(delta&&j>=0)q=unit(q*rotation(delta[g.offset+j]));
            t.rotation=unit(p.rotation*q);
            t.scale=product(p.scale,base[i].scale);
        }
        for(int i=0;i<g.count;++i){
            auto& s=skinning[i];
            s.rot=unit(world[i].rotation*inverse(g.rest[i].rotation));
            s.translation=world[i].position-rotate(s.rot,g.rest[i].position);
        }
        cloth::build_capsules(caps.data(),world.data(),g.model.id);
        legs.build(g.model.id,world);
        surface.resize(g.mesh.samples.size());
        for(size_t i=0;i<surface.size();++i)surface[i]=skin(g.mesh.samples[i],skinning);
    }
};
struct Take {
    const dance::Clip& clip;
    vector<Garment> actors;
    Stage stage{};
    int width=0;
    Take(const dance::Clip& c,const std::map<int,Model>& models,const fs::path& data):clip(c){
        stage.generation=1;
        for(int side=0;side<c.sides();++side){
            const auto& m=models.at(side?c.reply:c.lead);
            if(!clip.parts[side].matches(m.rig))throw std::runtime_error("Bind mismatch");
            stage.world[side]={0,0,0,inverse(c.parts[side].basis),{1,1,1}};
            actors.emplace_back(m,c.fabric[side],width,data);
            width+=int(actors.back().links.size());
        }
    }
    // Evaluate hand contact before cloth, exactly as at playback. Put both
    // actors in one stage frame so a partner's arms remain valid obstacles.
    void pose(int f,int side,const Track& track,Transform* local,dance::LiveFabric& hand)const{
        auto frame=stage;
        frame.time=float(f)/60.f;
        const auto& g=actors[side];
        std::copy(g.model.base.begin(),g.model.base.end(),local);
        if(!clip.apply(frame,side,local,g.count))throw std::runtime_error("Stage sample failed");
        if(clip.sides()==2)hand.apply(clip,frame,side,local,false);
        for(size_t i=0;i<track.bones.size();++i)local[track.bones[i]].rotation=track.values[f*track.bones.size()+i];
        auto basis=frame.world[side].rotation;
        local[0].position=rotate(basis,local[0].position);
        local[0].rotation=unit(basis*local[0].rotation);
    }
};
}

