#pragma once
#include "Rig.hpp"

namespace layers {
struct Particle {int side,sample;};
struct ContactPass {
    std::array<FramePose,2> pose;
    Scratch work;
    // One cell beyond a point's radius on each side covers every candidate.
    // Store full cell coordinates too, since hash collisions are not contacts.
    struct Cell {int x,y,z,next;};
    vector<Cell> cells;
    vector<int> head;
    explicit ContactPass(int width):work(width),head(8192){}
    int bucket(int x,int y,int z)const{
        return int((uint32_t(x)*73856093u^uint32_t(y)*19349663u^uint32_t(z)*83492791u)&8191u);
    }
    void response(const Garment& g,int side,int sample,V3 normal,int start){
        const auto& body=pose[side];
        const auto p=body.surface[sample];
        // Linearized motion of a weighted vertex under a local joint rotation.
        for(auto [j,amount]:g.influence[sample].joints){
            auto& link=g.links[j];
            const auto& t=body.world[link.bone];
            V3 arm=p-t.position;
            auto jac=rotate(inverse(t.rotation),cross(arm,normal))*(link.weight*amount);
            int i=g.offset+j;
            auto begin=work.grad.begin()+start;
            auto it=std::find_if(begin,work.grad.end(),[&](auto& grad){return grad.index==i;});
            if(it==work.grad.end())work.grad.push_back({i,jac});
            else it->j=it->j+jac;
        }
    }
    void constraint(const Take& take,Particle a,V3 normal,float depth,float softness,Particle b={-1,-1}){
        int start=int(work.grad.size());
        response(take.actors[a.side],a.side,a.sample,normal,start);
        if(b.side>=0)response(take.actors[b.side],b.side,b.sample,normal*(-1.f),start);
        float mag=0;
        for(int i=start;i<int(work.grad.size());++i)mag+=dot(work.grad[i].j,work.grad[i].j);
        if(mag>1.e-4f)work.rows.push_back({start,int(work.grad.size()),depth,softness,1.f/(mag+softness),0});
    }
    void body(const Take& take,int side){
        const auto& g=take.actors[side];
        auto& material=pose[side].surface;
        for(int i=0;i<int(material.size());++i){
            const auto& influence=g.influence[i];
            if(influence.joints.empty())continue;
            const V3 p=material[i];
            for(int other=0;other<take.clip.sides();++other){
                const auto hit=nearest(pose[other].legs,p,1.2f);
                float need=(side==other?influence.legLimit:.85f)-hit.gap;
                if(need>-.2f)constraint(take,{side,i},unit(hit.normal),std::min(need,4.f),6.f);
                auto& caps=pose[other].caps;
                float worst=-.25f;
                V3 direction{};
                for(size_t k=0;k<caps.size();++k){
                    const auto& c=caps[k];
                    V3 v=p-c.a;
                    float t=std::clamp(dot(v,c.ab)*c.inv_l2,0.f,1.f);
                    V3 radial=v-c.ab*t;
                    float r=c.ra+(c.rb-c.ra)*t+(other==side?influence.clearance[k]:.55f);
                    float available=r-worst;
                    if(available<=0||dot(radial,radial)>=available*available)continue;
                    float len=length(radial);
                    if(len<1.e-5f)continue;
                    worst=r-len;
                    direction=radial*(1.f/len);
                }
                if(worst>-.25f)constraint(take,{side,i},direction,std::min(worst,4.f),other==side?22.f:14.f);
            }
        }
        // Bound additional stretch relative to the original posed material.
        for(size_t i=0;i<g.mesh.edges.size();++i){
            auto [a,b]=g.mesh.edges[i];
            const auto& ref=g.mesh.samples;
            V3 arm=material[b]-material[a];
            float length0=length(ref[b].rest-ref[a].rest);
            float limit=1.36f*length0+.75f;
            if(dot(arm,arm)<=limit*limit)continue;
            const float len=length(arm);
            constraint(take,{side,a},arm*(1.f/len),len-limit,120.f,{side,b});
        }
    }
    void separate(const Take& take,const vector<Particle>& points){
        constexpr float gap=3.65f,cell=gap*2.f;
        std::fill(head.begin(),head.end(),-1);
        cells.resize(points.size());
        for(int i=0;i<int(points.size());++i){
            auto a=points[i];
            const auto& ga=take.actors[a.side];
            const auto& va=ga.mesh.samples[a.sample];
            V3 p=pose[a.side].surface[a.sample];
            const int x=int(std::floor((p.x-gap)/cell)),y=int(std::floor((p.y-gap)/cell)),z=int(std::floor((p.z-gap)/cell));
            for(int ix=x;ix<=x+1;++ix)for(int iy=y;iy<=y+1;++iy)for(int iz=z;iz<=z+1;++iz)
              for(int j=head[bucket(ix,iy,iz)];j>=0;j=cells[j].next){
                const auto& c=cells[j];
                if(c.x!=ix||c.y!=iy||c.z!=iz)continue;
                const auto b=points[j];
                const auto& gb=take.actors[b.side];
                const auto& vb=gb.mesh.samples[b.sample];
                if(a.side==b.side&&va.kind==vb.kind)continue;
                V3 arm=p-pose[b.side].surface[b.sample];
                const float d2=dot(arm,arm);
                if(d2>=gap*gap||d2<1.e-8f)continue;
                if(ga.influence[a.sample].joints.empty()&&gb.influence[b.sample].joints.empty())continue;
                if(va.kind==Leg||vb.kind==Leg){
                    if(a.side!=b.side||(va.kind!=Foot&&vb.kind!=Foot))continue;
                    auto fixed=va.kind==Leg?a:b;
                    auto moving=va.kind==Leg?b:a;
                    const auto& sample=ga.mesh.samples[fixed.sample];
                    auto normal=rotate(pose[a.side].skinning[sample.bone[0]].rot,ga.influence[fixed.sample].radial);
                    auto delta=va.kind==Leg?arm*(-1.f):arm;
                    float plane=dot(normal,delta);
                    if(d2-plane*plane>5.f)continue;
                    float want=std::min(.55f,.85f*length(va.rest-vb.rest));
                    if(plane<want)constraint(take,moving,normal,want-plane,9.f);
                    continue;
                }
                const float len=std::sqrt(d2);
                auto clothLayer=[](int k){return k==Skirt||k==Torso||k==Sleeve||k==Branch;};
                const bool apparel=a.side==b.side&&clothLayer(va.kind)&&clothLayer(vb.kind);
                const bool sleeveContact=apparel&&(va.kind==Sleeve||vb.kind==Sleeve);
                bool pin=a.side==b.side&&((va.kind==Head&&vb.kind==Hair)||(vb.kind==Head&&va.kind==Hair));
                float target=sleeveContact?gap:(apparel||pin?3.1f:2.6f);
                if(a.side==b.side)target=std::min(target,.84f*length(va.rest-vb.rest));
                if(len>=target)continue;
                constraint(take,a,arm*(1.f/len),target-len,sleeveContact?12.f:pin?9.f:apparel?32.f:62.f,b);
            }
            auto& c=cells[i];
            c.x=int(std::floor(p.x/cell));c.y=int(std::floor(p.y/cell));c.z=int(std::floor(p.z/cell));
            auto& first=head[bucket(c.x,c.y,c.z)];
            c.next=first;first=i;
        }
    }
};
// A symmetric filter acts only on the added tracks. It has no look-ahead
// delay at playback. Handle the entire take to avoid filter seams at blocks.
inline void smoothTracks(const Take& take,std::array<Track,2>& result){
    for(int side=0;side<take.clip.sides();++side){
        const auto& g=take.actors[side];
        auto& out=result[side];
        vector<Q> source(take.clip.frames);
        for(const auto& link:g.links){
            for(int f=0;f<take.clip.frames;++f)source[f]=out.values[f*out.bones.size()+link.slot];
            // Smooth isolated jumps inherited from the coarse secondary pass.
            for(int pass=0;pass<4;++pass)for(int i=12;i<take.clip.frames-12;++i){
                int f=(pass&1)?take.clip.frames-1-i:i;
                auto a=source[f-1],b=source[f],c=source[f+1];
                float peak=std::min(std::abs((a*inverse(b)).w),std::abs((c*inverse(b)).w));
                if(peak<std::cos(6.f*radians))source[f]=slerp(b,slerp(a,c,.5f),.7f);
            }
            for(int f=12;f<take.clip.frames-12;++f){
                const Q q=source[f];
                auto bilateral=[&](int d){return logRotation(source[f-d]*inverse(q))+logRotation(source[f+d]*inverse(q));};
                auto change=(bilateral(1)*15.f+bilateral(2)*6.f+bilateral(3))*(1.f/64.f);
                out.values[f*out.bones.size()+link.slot]=unit(rotation(limited(change,3.f*radians))*q);
            }
        }
    }
}
struct LayerBlock {
    const Take& take;
    const int first,frames,n;
    vector<Transform> base[2];
    vector<Particle> points;
    vector<V3> guide,offset,next;
    LayerBlock(const Take& t,int start,int end,int threads)
      :take(t),first(start),frames(end-start),n(t.width),guide(frames*n),offset(frames*n),next(frames*n){
        for(int side=0;side<take.clip.sides();++side){
            const auto& g=t.actors[side];
            for(int i=0;i<int(g.mesh.samples.size());++i)points.push_back({side,i});
            base[side].resize(size_t(frames)*g.count);
        }
        auto hands=std::make_unique<dance::LiveFabric[]>(threads);
        vector<Joint> joint(size_t(frames)*n);
        vector<vector<Transform>> temp(threads);
        parallelFrames(0,frames,threads,[&](int f,int w){
            for(int side=0;side<take.clip.sides();++side){
                const auto& g=t.actors[side];
                auto local=base[side].data()+f*g.count;
                take.pose(first+f,side,take.clip.fabric[side],local,hands[w]);
                auto& world=temp[w];
                world.resize(g.count);
                dance::LiveFabric::component(local,world.data(),g.model.id,g.count);
                for(int j=0;j<int(g.links.size());++j){
                    const auto& link=g.links[j];
                    const auto& b=world[link.bone];
                    joint[f*n+g.offset+j]={b.position+rotate(b.rotation,link.tip),b.rotation};
                }
            }
        });
        // Work in joint-local coordinates. A rigid translation at constant
        // speed drives no deflection. Only acceleration and the change in
        // gravity relative to the authored bind direction add lag.
        for(const auto& g:t.actors)for(int j=0;j<int(g.links.size());++j){
            const auto& link=g.links[j];
            V3 angle{},velocity{};
            const V3 down{0,0,-1},axis=unit(link.tip);
            const V3 neutral=rotate(inverse(g.rest[link.bone].rotation),down);
            float spring=link.kind==Hair?18.f:15.f;
            for(int f=0;f<frames;++f){
                const int i=f*n+g.offset+j;
                const auto& here=joint[i];
                const int h=std::min({5,f,frames-f-1});
                V3 acceleration{};
                if(h>0)acceleration=(joint[i-h*n].position+joint[i+h*n].position-here.position*2.f)*(3600.f/(h*h));
                V3 force=rotate(inverse(here.rot),down*300.f-acceleration*1.12f)-neutral*300.f;
                V3 target=limited(cross(axis,force)*(link.weight/5300.f),link.limit*.70f);
                velocity=(velocity+(target-angle)*(spring*spring/60.f))*std::exp(-1.38f*spring/60.f);
                angle=angle+velocity*(1.f/60.f);
                guide[i]=offset[i]=angle;
            }
        }
    }
    void solve(int threads,int iterations){
        vector<ContactPass> team;
        for(int w=0;w<threads;++w)team.emplace_back(n);
        for(int pass=0;pass<iterations;++pass){
            parallelFrames(0,frames,threads,[&](int f,int w){
                auto& c=team[w];
                auto& work=c.work;
                work.rows.clear();work.grad.clear();
                for(int side=0;side<take.clip.sides();++side){
                    const auto& g=take.actors[side];
                    c.pose[side].update(g,base[side].data()+f*g.count,offset.data()+f*n);
                }
                for(int j=0;j<n;++j)work.change[j]={};
                for(const auto& g:take.actors)for(int j=0;j<int(g.links.size());++j){
                    const int k=g.offset+j;
                    work.change[k]=(guide[f*n+k]-offset[f*n+k])*(.28f/g.links[j].weight);
                }
                for(int s=0;s<take.clip.sides();++s)c.body(take,s);
                c.separate(take,points);
                work.sweep(4,int(work.rows.size()));
                for(const auto& g:take.actors)for(int j=0;j<int(g.links.size());++j){
                    int k=g.offset+j,i=f*n+k;
                    const auto& link=g.links[j];
                    auto step=limited(work.change[k]*link.weight,.105f);
                    next[i]=limited(offset[i]+step*.76f,link.limit);
                }
            });
            for(int f=0;f<frames;++f)for(int j=0;j<n;++j){
                auto value=[&](int delta){return next[std::clamp(f+delta,0,frames-1)*n+j];};
                offset[f*n+j]=(value(0)*6.f+(value(-1)+value(1))*4.f+value(-2)+value(2))*(1.f/16.f);
            }
        }
    }
    void apply(int start,int end,std::array<Track,2>& result)const{
        for(int side=0;side<take.clip.sides();++side){
            const auto& g=take.actors[side];
            auto& out=result[side];
            for(int f=start;f<end;++f){
                const float fadeIn=smooth_weight((f-11.f)/18.f),fadeOut=smooth_weight((take.clip.frames-12.f-f)/18.f);
                if(fadeIn*fadeOut==0)continue;
                for(int j=0;j<int(g.links.size());++j){
                    const auto& link=g.links[j];
                    auto& q=out.values[f*out.bones.size()+link.slot];
                    V3 correction=offset[(f-first)*n+g.offset+j]*(fadeIn*fadeOut);
                    if(dot(correction,correction)>1.e-12f)q=unit(q*rotation(correction));
                }
            }
        }
    }
};

template<class Progress>
void bake(const Take& take,int threads,std::array<Track,2>& result,Progress step){
    const int frames=take.clip.frames;
    if(frames<64||take.width==0)return;
    // Each block starts from the same immutable base pass. The halo covers
    // the spring history, frame smoothing and interpolation at both ends.
    constexpr int blockSize=960,pad=48;
    for(int first=0;first<frames;first+=blockSize){
        int end=std::min(frames,first+blockSize);
        LayerBlock block(take,std::max(0,first-pad),std::min(frames,end+pad),threads);
        block.solve(threads,6);
        block.apply(first,end,result);
        step(end);
    }
    smoothTracks(take,result);
}
}

