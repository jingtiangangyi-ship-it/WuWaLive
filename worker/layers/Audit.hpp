#pragma once
// Hold-out measurement. The response solver never reads these triangles.
namespace layers {
struct Box{
    V3 lo,hi;
    void add(V3 p){
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
    bool hits(const Box& b)const{
        return hi.x>=b.lo.x&&lo.x<=b.hi.x&&hi.y>=b.lo.y&&lo.y<=b.hi.y&&hi.z>=b.lo.z&&lo.z<=b.hi.z;
    }
};
struct Section {
    struct Split {int first,last,left,right;};
    vector<Split> nodes;
    vector<Triangle> faces;
    int split(const Mesh& mesh,int a,int b){
        int key=int(nodes.size());
        nodes.push_back({a,b,0,0});
        if(b-a>6){
            auto center=[&](Triangle t){return mesh.samples[t[0]].rest+mesh.samples[t[1]].rest+mesh.samples[t[2]].rest;};
            auto p=center(faces[a]);
            Box box{p,p};
            for(int i=a+1;i<b;++i)box.add(center(faces[i]));
            auto span=box.hi-box.lo;
            int axis=span.x>span.y?0:1;
            if(coord(span,axis)<span.z)axis=2;
            int mid=(a+b)/2;
            std::nth_element(faces.begin()+a,faces.begin()+mid,faces.begin()+b,
                [&](Triangle lhs,Triangle rhs){return coord(center(lhs),axis)<coord(center(rhs),axis);});
            int left=split(mesh,a,mid),right=split(mesh,mid,b);
            nodes[key].left=left;nodes[key].right=right;
        }
        return key;
    }
};
struct Surface {
    Mesh source;
    std::array<Section,12> layer;
    Surface(const Garment& g):source("check/surfaces",g.model.id,g.count,true){
        for(auto t:source.triangles)layer[source.samples[t[0]].kind].faces.push_back(t);
        for(auto& piece:layer)if(!piece.faces.empty())piece.split(source,0,int(piece.faces.size()));
    }
};
struct PosedMesh {
    vector<V3> p;
    std::array<vector<Box>,12> boxes,faceBounds;
    void update(const Surface& model,const FramePose& actor){
        p.resize(model.source.samples.size());
        for(size_t i=0;i<p.size();++i)p[i]=skin(model.source.samples[i],actor.skinning);
        for(int k=1;k<12;++k){
            const auto& layer=model.layer[k];
            auto& bounds=boxes[k];bounds.resize(layer.nodes.size());
            auto& tri=faceBounds[k];tri.resize(layer.faces.size());
            for(size_t i=0;i<tri.size();++i){
                auto [a,b,c]=layer.faces[i];
                tri[i]={p[a],p[a]};tri[i].add(p[b]);tri[i].add(p[c]);
            }
            for(int i=int(bounds.size())-1;i>=0;--i){
                auto nd=layer.nodes[i];
                if(nd.right){
                    bounds[i]=bounds[nd.left];bounds[i].add(bounds[nd.right].lo);bounds[i].add(bounds[nd.right].hi);
                }else{
                    bounds[i]=tri[nd.first];
                    for(int j=nd.first+1;j<nd.last;++j){bounds[i].add(tri[j].lo);bounds[i].add(tri[j].hi);}
                }
            }
        }
    }
};
// Intersect the two independently skinned triangles with the opposite
// planes. Count only the common nonzero interval, excluding coplanar seams.
inline float cut(const vector<V3>& a,Triangle x,const vector<V3>& b,Triangle y){
    V3 pa[3]={a[x[0]],a[x[1]],a[x[2]]};
    V3 pb[3]={b[y[0]],b[y[1]],b[y[2]]};
    auto na=cross(pa[1]-pa[0],pa[2]-pa[0]);
    auto nb=cross(pb[1]-pb[0],pb[2]-pb[0]);
    auto line=cross(na,nb);
    float len=length(line);
    if(len<1.e-6f)return 0;
    line=line*(1.f/len);
    auto interval=[&](V3* p,V3 normal,V3 origin,float& lo,float& hi){
        float d[3]{};
        for(int i=0;i<3;++i)d[i]=dot(p[i]-origin,normal);
        if(std::min({d[0],d[1],d[2]})>=-1.e-6f||std::max({d[0],d[1],d[2]})<=1.e-6f)return false;
        lo=1.e9f;hi=-1.e9f;
        for(int i=0;i<3;++i){
            const int j=(i+1)%3;
            if((d[i]>=0)==(d[j]>=0))continue;
            auto middle=p[i]+(p[j]-p[i])*(d[i]/(d[i]-d[j]));
            float value=dot(middle-pa[0],line);
            lo=std::min(lo,value);hi=std::max(hi,value);
        }
        return hi>lo;
    };
    float l0,r0,l1,r1;
    if(!interval(pa,nb,pb[0],l0,r0)||!interval(pb,na,pa[0],l1,r1))return 0;
    return std::max(0.f,std::min(r0,r1)-std::max(l0,l1));
}
struct Pair {
    const Section& tree;
    const PosedMesh& mesh;
    int k;
};
struct Metric {double length=0;int pairs=0;};
inline void measure(const Pair& a,int i,const Pair& b,int j,Metric& value){
    if(!a.mesh.boxes[a.k][i].hits(b.mesh.boxes[b.k][j]))return;
    auto x=a.tree.nodes[i],y=b.tree.nodes[j];
    if(x.right&&(!y.right||x.last-x.first>=y.last-y.first)){
        measure(a,x.left,b,j,value);measure(a,x.right,b,j,value);
    }else if(y.right){
        measure(a,i,b,y.left,value);measure(a,i,b,y.right,value);
    }else for(int h=x.first;h<x.last;++h)for(int f=y.first;f<y.last;++f){
        if(!a.mesh.faceBounds[a.k][h].hits(b.mesh.faceBounds[b.k][f]))continue;
        const float arc=cut(a.mesh.p,a.tree.faces[h],b.mesh.p,b.tree.faces[f]);
        if(arc>.005f){value.length+=arc;++value.pairs;}
    }
}
struct Comparison {
    int side,peer,layer,other;
    Metric oldResult,newResult;
};
struct Scan {
    vector<Transform> local;
    std::array<FramePose,2> body;
    std::array<PosedMesh,2> mesh;
    std::unique_ptr<dance::LiveFabric> hands=std::make_unique<dance::LiveFabric>();
    void compare(const Take& take,const vector<Surface>& surface,const Track* tracks,int frame,
                 vector<Comparison>& result,bool after){
        for(int s=0;s<take.clip.sides();++s){
            const auto& g=take.actors[s];
            local.resize(g.count);
            take.pose(frame,s,tracks[s],local.data(),*hands);
            body[s].update(g,local.data(),nullptr);
            mesh[s].update(surface[s],body[s]);
        }
        auto moving=[](int k){return k<=Branch;};
        for(int a=0;a<take.clip.sides();++a)for(int b=a;b<take.clip.sides();++b)
          for(int i=1;i<12;++i)for(int j=(a==b?i+1:1);j<12;++j){
            if(!moving(i)&&!moving(j))continue;
            const auto& first=surface[a].layer[i];
            const auto& second=surface[b].layer[j];
            if(first.nodes.empty()||second.nodes.empty())continue;
            Metric value;
            measure({first,mesh[a],i},0,{second,mesh[b],j},0,value);
            if(!value.pairs)continue;
            if(!after)result.push_back({a,b,i,j,value,{}});
            else{
                auto pos=std::find_if(result.begin(),result.end(),[&](auto& row){
                    return row.side==a&&row.peer==b&&row.layer==i&&row.other==j;});
                if(pos==result.end())result.push_back({a,b,i,j,{},value});
                else pos->newResult=value;
            }
        }
    }
};
inline void motion(const Take& take,const Track* changed,const fs::path& out){
    std::ofstream m(out/"motion.csv");
    m<<"side,kind,bone,original_rms,new_rms,change_rms,old_bend,new_bend,old_step,new_step\n";
    auto& c=take.clip;
    for(int s=0;s<c.sides();++s){
        auto& prev=c.fabric[s];
        auto& updated=changed[s];
        const auto& g=take.actors[s];
        for(const auto& node:g.links){
            auto get=[&](const Track& tr,int f){return tr.values[f*tr.bones.size()+node.slot];};
            double base=0,modified=0,change=0,oldBend=0,newBend=0;
            float peak0=0,peak1=0;
            V3 last[2]{};
            for(int f=0;f<c.frames;++f){
                auto old=get(prev,f),q=get(updated,f);
                const auto data=c.parts[s].at(f)+3+4*node.bone;
                Q ref{data[0],data[1],data[2],data[3]};
                auto energy=[](Q first,Q second){
                    auto r=logRotation(first*inverse(second));
                    return dot(r,r);
                };
                base+=energy(old,ref);modified+=energy(q,ref);change+=energy(old,q);
                if(!f)continue;
                const V3 steps[]{logRotation(old*inverse(get(prev,f-1))),logRotation(q*inverse(get(updated,f-1)))};
                peak0=std::max(peak0,length(steps[0]));peak1=std::max(peak1,length(steps[1]));
                if(f>1){
                    auto d0=steps[0]-last[0],d1=steps[1]-last[1];
                    oldBend+=dot(d0,d0);newBend+=dot(d1,d1);
                }
                last[0]=steps[0];last[1]=steps[1];
            }
            auto deg=[&](double x){return std::sqrt(x/c.frames)/radians;};
            m<<s<<','<<node.kind<<','<<node.bone<<','<<deg(base)<<','<<deg(modified)<<','<<deg(change)
             <<','<<deg(oldBend)<<','<<deg(newBend)<<','<<peak0/radians<<','<<peak1/radians<<'\n';
        }
    }
}
inline void audit(const Take& take,const fs::path& destination,int threads,int stride){
    const auto& clip=take.clip;
    dance::Clip other;
    other.lead=clip.lead;other.reply=clip.reply;other.frames=clip.frames;
    other.fabric_path=destination/clip.fabric_path.filename();
    vector<Surface> surface;
    for(int s=0;s<clip.sides();++s){
        other.parts[s].count=clip.parts[s].count;
        surface.emplace_back(take.actors[s]);
    }
    if(!other.read_fabric()||other.fitted_sides!=clip.fitted_sides||stride<1)throw std::runtime_error("Cannot audit result");
    motion(take,other.fabric,destination);
    vector<Scan> team(threads);
    const int frames=(clip.frames+stride-1)/stride;
    vector<vector<Comparison>> report(frames);
    parallelFrames(0,frames,threads,[&](int i,int w){
        team[w].compare(take,surface,clip.fabric,i*stride,report[i],false);
        team[w].compare(take,surface,other.fabric,i*stride,report[i],true);
    });
    std::ofstream out(destination/"cuts.csv");
    out<<"frame,a,b,x,y,old_cm,new_cm,old_n,new_n\n";
    for(int f=0;f<frames;++f)for(auto& r:report[f]){
        out<<f*stride<<','<<r.side<<','<<r.peer<<','<<r.layer<<','<<r.other<<','<<r.oldResult.length<<','
           <<r.newResult.length<<','<<r.oldResult.pairs<<','<<r.newResult.pairs<<'\n';
    }
    std::cout<<"mesh audit frames="<<frames<<" stride="<<stride<<std::endl;
}
}

