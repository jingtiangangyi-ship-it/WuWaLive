#include "Panels.hpp"
namespace fabric_fit {
using Clock=std::chrono::steady_clock;

// Retain only the triangles needed for the active contact pass.
struct Layer {
    Surface surface;
    vector<int> slots;
    Layer(const Garment& g,const Track& track):surface(g){
        auto& src=surface.source;
        vector<int> index(src.samples.size(),-1);
        vector<SamplePoint> points;
        for(int k=1;k<12;k++){
            auto& piece=surface.layer[k];
            bool clothing=k==Skirt||k==Branch||k==Sleeve;
            bool obstacle=k==Leg;
            if(!clothing&&!obstacle){
                piece={};
                continue;
            }
            for(auto& tri:piece.faces)for(int& i:tri){
                if(index[i]<0){
                    index[i]=int(points.size());
                    points.push_back(src.samples[i]);
                }
                i=index[i];
            }
        }
        src.samples.swap(points);
        for(int k=0;k<int(track.bones.size());k++){
            int kind=g.mesh.kind[track.bones[k]];
            if(!g.simulated[track.bones[k]]&&(kind==Skirt||kind==Branch||kind==Sleeve))slots.push_back(k);
        }
    }
};

struct Actor {
    vector<Transform> local;
    FramePose pose;
    PosedMesh mesh;
    Scratch work;
    vector<int> enabled;
    explicit Actor(int n):local(n),work(n),enabled(n){}
    void update(const Garment& g,const Layer& layer){
        pose.update(g,local.data(),nullptr);
        mesh.update(layer.surface,pose);
        work.grad.clear();
        work.rows.clear();
        std::fill(work.change.begin(),work.change.end(),V3{});
    }
    V3 center(const Garment& g)const{return pose.world[g.model.rig.index[2]].position;}
    void push(const Garment& g,const Layer& layer,int vertex,V3 dir,float distance){
        const auto& v=layer.surface.source.samples[vertex];
        int start=int(work.grad.size());
        for(int j=0;j<4;j++)if(v.weight[j]>0){
            int bone=v.bone[j];
            auto& skinning=pose.skinning[bone];
            V3 p=rotate(skinning.rot,v.rest)+skinning.translation;
            for(int b=bone;b>0;b=g.parents[b])if(enabled[b]){
                V3 gradient=cross(p-pose.world[b].position,dir)*v.weight[j];
                int i=start;
                while(i<int(work.grad.size())&&work.grad[i].index!=b)++i;
                if(i==int(work.grad.size()))work.grad.push_back({b,gradient});
                else work.grad[i].j=work.grad[i].j+gradient;
            }
        }
        float norm=0;
        for(int i=start;i<int(work.grad.size());i++)norm+=dot(work.grad[i].j,work.grad[i].j);
        constexpr float softness=55.f;
        if(norm>.001f)work.rows.push_back({start,int(work.grad.size()),distance,softness,1.f/(norm+softness),0});
    }
};

struct Frame {
    vector<Actor> actor;
    std::unique_ptr<dance::LiveFabric> hands=std::make_unique<dance::LiveFabric>();
    Frame(const Take& take,const vector<Layer>& layers){
        for(int s=0;s<take.clip.sides();s++){
            actor.emplace_back(take.actors[s].count);
            for(int k:layers[s].slots)actor.back().enabled[take.clip.fabric[s].bones[k]]=1;
        }
    }
    void solve(const Take& take,const vector<Layer>& layers,int f,V3* result){
        int sides=take.clip.sides();
        for(int s=0;s<sides;s++){
            auto& a=actor[s];
            take.pose(f,s,take.clip.fabric[s],a.local.data(),*hands);
        }
        float best=1.e30f;
        for(int pass=0;pass<=9;pass++){
            for(int s=0;s<sides;s++)actor[s].update(take.actors[s],layers[s]);
            float cost=0;
            auto visit=[&](int s,int x,int t,int y,auto hit){
                auto& a=layers[s].surface.layer[x];
                auto& b=layers[t].surface.layer[y];
                if(a.nodes.empty()||b.nodes.empty())return;
                intersect({a,actor[s].mesh,x},0,{b,actor[t].mesh,y},0,hit);
            };
            auto separation=unit(actor[0].center(take.actors[0])-actor[1].center(take.actors[1]));
            for(int x:{Skirt,Branch,Sleeve})for(int y:{Skirt,Branch,Sleeve}){
                visit(0,x,1,y,[&](Triangle left,Triangle right,float arc){
                    cost+=arc;
                    for(int j:left)actor[0].push(take.actors[0],layers[0],j,separation,1.5f);
                    for(int j:right)actor[1].push(take.actors[1],layers[1],j,separation*(-1.f),1.5f);
                });
            }
            for(int s=0;s<sides;s++)for(int t=0;t<sides;t++)for(int k:{Skirt,Branch}){
                visit(s,k,t,Leg,[&](Triangle cloth,Triangle,float arc){
                    cost+=arc*(s==t?9.f:3.f);
                    for(int j:cloth){
                        auto p=actor[s].mesh.p[j];
                        auto hit=nearest(actor[t].pose.legs,p,8.f);
                        if(hit.gap<8.f)actor[s].push(take.actors[s],layers[s],j,hit.normal,2.f);
                    }
                });
            }
            if(!pass&&cost==0)return;
            if(cost+pass*1.2f<best){
                best=cost+pass*1.2f;
                size_t i=0;
                for(int s=0;s<sides;s++){
                    const auto& track=take.clip.fabric[s];
                    for(int k:layers[s].slots){
                        int b=track.bones[k];
                        auto base=track.values[f*track.bones.size()+k];
                        result[i++]=pass?logRotation(inverse(base)*actor[s].local[b].rotation):V3{};
                    }
                }
            }
            if(!cost||pass==9)break;
            for(int s=0;s<sides;s++){
                auto& a=actor[s];
                auto& w=a.work;
                w.sweep(4,int(w.rows.size()));
                for(int k:layers[s].slots){
                    int b=take.clip.fabric[s].bones[k];
                    auto local=rotate(inverse(a.pose.world[b].rotation),limited(w.change[b],.045f));
                    auto& q=a.local[b].rotation;
                    q=unit(q*rotation(local*.82f));
                }
            }
        }
    }
};

void compute(const Take& take,dance::Clip& clip){
    vector<Layer> layers;
    int width=0;
    for(int s=0;s<clip.sides();s++){
        layers.emplace_back(take.actors[s],clip.fabric[s]);
        width+=int(layers.back().slots.size());
    }
    if(!width)return;
    vector<Frame> pool;
    for(int i=0;i<threads;i++)pool.emplace_back(take,layers);
    const int n=clip.frames;
    vector<V3> delta(n*width);
    parallelFrames(0,n,threads,[&](int f,int w){
        pool[w].solve(take,layers,f,delta.data()+f*width);
    });
    // Check blended panels against the legs.
    int column=0;
    for(int s=0;s<clip.sides();s++){
        auto& track=clip.fabric[s];
        const auto& layer=layers[s];
        const auto& g=take.actors[s];
        int count=int(layer.slots.size());
        vector<V3> smoothed(n*count);
        vector<float> allowed(n,1.f);
        parallelFrames(0,n,threads,[&](int f,int w){
            auto& frame=pool[w];
            auto& a=frame.actor[s];
            bool changed=false;
            for(int i=0;i<count;i++){
                V3 shift{};
                for(int j=-4;j<=4;j++)
                    shift=shift+delta[std::clamp(f+j,0,n-1)*width+column+i]*float(5-std::abs(j));
                smoothed[f*count+i]=shift*(1.f/25);
                changed|=dot(shift,shift)>1.e-12f;
            }
            if(!changed)return;
            auto measure=[&](int x,int y){
                auto& first=layer.surface.layer[x];
                auto& second=layer.surface.layer[y];
                float total=0;
                if(first.nodes.empty()||second.nodes.empty())return total;
                auto sum=[&](Triangle,Triangle,float arc){total+=arc;};
                intersect({first,a.mesh,x},0,{second,a.mesh,y},0,sum);
                return total;
            };
            auto score=[&](){
                a.update(g,layer);
                return measure(Skirt,Leg)+measure(Branch,Leg);
            };
            take.pose(f,s,track,a.local.data(),*frame.hands);
            float initial=score();
            for(int i=0;i<count;i++){
                auto& q=a.local[track.bones[layer.slots[i]]].rotation;
                q=unit(q*rotation(smoothed[f*count+i]));
            }
            if(score()>initial+.1f)allowed[f]=0;
        });
        for(int f=0;f<n;f++){
            float weight=allowed[f];
            for(int j=-3;j<=3;j++)
                weight=std::min(weight,allowed[std::clamp(f+j,0,n-1)]+std::abs(j)*.3f);
            if(weight==0)continue;
            for(int i=0;i<count;i++){
                auto shift=smoothed[f*count+i];
                if(dot(shift,shift)<1.e-14f)continue;
                auto& q=track.values[f*track.bones.size()+layer.slots[i]];
                q=unit(q*rotation(shift*weight));
            }
        }
        column+=count;
    }
}
}
