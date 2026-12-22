#pragma once
// mmd.20 six-pass local contact correction.
#include "Contact.hpp"
namespace drape {
// A grazing contact may have useful local gradients. In a deeply crossed
// fold the two sides push against each other. Test smooth, finite movements
// of the affected panel and evaluate the whole interval before taking one.
struct WindowSearch {
    const SolveData& d;
    const vector<Edge> edges;
    vector<Q> x;
    const int n;
    static constexpr int radius=11;
    struct Peak {float depth=0;int index=-1;V3 normal{};};
    struct Hit {float loss=0;Peak own,peer;};
    struct Penalty {float contact,ground;};
    struct State {
        vector<V3> points,trial;
        vector<Q> q;
        vector<float> bend;
        vector<Penalty> penalties;
        Hit hit;
    };
    struct Affected {
        vector<int> samples,edges;
        vector<unsigned char> moves;
    };
    struct Option {vector<V3> move;float score=0;};
    explicit WindowSearch(const SolveData& input,vector<Q> rotations,vector<Edge> constraints)
        :d(input),edges(std::move(constraints)),x(std::move(rotations)),n(d.width){}
    int width=radius;
    float kernel(int offset)const{
        float t=std::min(1.f,std::abs(float(offset))/(width+1.f));
        return std::pow(1.f-t*t,4.f);
    }
    Penalty accumulate(Hit& h,int f,int j,V3 y)const{
        const auto& frame=d.frame[f];
        auto a=nearest(frame.own,y,.4f),b=nearest(frame.peer,y,.5f);
        float u=std::max(0.f,std::min(.4f,d.samples[j].allow)-a.gap);
        float v=std::max(0.f,.5f-b.gap);
        Penalty penalty{u*(u+1.5f)+1.4f*v*(v+1.5f),0};
        h.loss+=penalty.contact;
        if(u>h.own.depth)h.own={u,j,unit(a.normal)};
        if(v>h.peer.depth)h.peer={v,j,unit(b.normal)};
        if(d.stage){
            const float z=std::max(0.f,.3f-frame.height(y));
            penalty.ground=z*(z+1.5f);
            h.loss+=penalty.ground;
            if(z>h.own.depth)h.own={z,j,frame.up};
        }
        return penalty;
    }
    void state(int f,State& s,bool full)const{
        const auto q=x.data()+f*n;
        s.q.resize(n);s.hit={};
        s.points.resize(d.samples.size());
        for(int j=0;j<n;++j)s.q[j]=slerp(q[j],slerp(q[j-n],q[j+n],.5f),.5f);
        if(full){
            s.penalties.resize(d.samples.size());
            s.bend.resize(n);
            for(int j=0;j<n;++j){
                int parent=d.lookup[d.parent[d.ids[j]]];
                if(parent>=0)s.bend[j]=std::max(length(logRotation(s.q[j]*inverse(s.q[parent]))),52*radians);
            }
            for(size_t j=0;j<d.samples.size();++j)s.points[j]=d.position(j,f,s.q.data());
            s.trial=s.points;
        }
        for(int j:d.active){
            if(!full)s.points[j]=d.position(j,f,s.q.data());
            auto penalty=accumulate(s.hit,f,j,s.points[j]);
            if(full)s.penalties[j]=penalty;
        }
    }
    // Damped least-squares point displacement using the exact skin weights.
    // J*J' is only 3x3, even for a vertex shared by several chains.
    vector<V3> steer(const State& s,int sample,V3 shift)const{
        const auto& p=d.samples[sample];
        V3 b[3]={{16,0,0},{0,16,0},{0,0,16}};
        for(auto [j,r]:p.terms){
            V3 u=rotate(s.q[j],r);
            for(int k=0;k<3;++k)b[k]=b[k]+cross(u,cross(axes[k],u));
        }
        V3 v=(cross(b[1],b[2])*shift.x+cross(b[2],b[0])*shift.y+cross(b[0],b[1])*shift.z)
            *(1.f/dot(b[0],cross(b[1],b[2])));
        vector<V3> delta(n);
        for(auto [j,r]:p.terms)delta[j]=limited(cross(rotate(s.q[j],r),v),.27f);
        return delta;
    }
    // Compare against the same material positions, including seam strain
    // and the turn at each joint. A free fold incurs no straightening cost.
    // All candidate directions for one peak use the same set of joints.
    // Unrelated vertices keep their exact contact terms. Add those terms in
    // the original sample order, including ground pressure as a separate add.
    Affected affected(int peak)const{
        Affected result;
        vector<unsigned char> jointsInMove(n);
        for(const auto& term:d.samples[peak].terms)jointsInMove[term.node]=1;
        result.moves.resize(d.samples.size());
        for(int i=0;i<int(d.samples.size());++i){
            for(const auto& term:d.samples[i].terms)if(jointsInMove[term.node]){
                result.samples.push_back(i);
                result.moves[i]=1;
                break;
            }
        }
        for(int i=0;i<int(edges.size());++i){
            const auto& e=edges[i];
            if(e.resistant&&(result.moves[e.a]||result.moves[e.b]))result.edges.push_back(i);
        }
        return result;
    }
    float cost(State& s,int f,const vector<V3>& delta,float weight,const Affected& moved,vector<Q>& q,float cutoff)const{
        float loss=0;
        auto& points=s.trial;
        for(int j=0;j<n;++j){
            q[j]=unit(rotation(delta[j]*weight)*s.q[j]);
            int p=d.lookup[d.parent[d.ids[j]]];
            if(p<0)continue;
            float angle=length(logRotation(q[j]*inverse(q[p])));
            float over=std::max(0.f,angle-s.bend[j]);
            loss+=1800.f*over*over;
        }
        if(loss>=cutoff)return loss;
        float motion=0;
        for(int i:moved.samples){
            V3 dp{};
            for(auto [j,r]:d.samples[i].terms)if(dot(delta[j],delta[j])>1.e-10f)
                dp=dp+rotate(q[j],r)-rotate(s.q[j],r);
            points[i]=s.points[i]+dp;
            motion=std::max(motion,dot(dp,dp));
        }
        loss+=.055f*motion;
        float extra=std::max(0.f,std::sqrt(motion)-.068f*(width+1)*(width+1));
        loss+=10.f*extra*extra;
        if(loss>=cutoff)return loss;
        Hit h;
        for(int j:d.active){
            if(moved.moves[j])accumulate(h,f,j,points[j]);
            else{
                h.loss+=s.penalties[j].contact;
                if(d.stage)h.loss+=s.penalties[j].ground;
            }
        }
        for(int index:moved.edges){
            const auto& e=edges[index];
            float l=length(points[e.a]-points[e.b]);
            if(l<e.limit)continue;
            float inc=std::max(0.f,l-std::max(e.limit,length(s.points[e.a]-s.points[e.b])));
            loss+=.35f*inc*inc;
        }
        return loss+h.loss;
    }
    int correct(int f,bool peer){
        State interval[2*radius+1];
        auto& center=interval[radius];
        state(f,center,true);
        const auto& peak=peer?center.hit.peer:center.hit.own;
        if(peak.index<0||peak.depth<=.95f)return 0;
        const auto moved=affected(peak.index);
        vector<Option> options;
        vector<Q> trial(n);
        const float cutoff=center.hit.loss*.99f;
        auto propose=[&](V3 shift){
            auto move=steer(center,peak.index,shift);
            float value=cost(center,f,move,1.f,moved,trial,cutoff);
            if(value<cutoff)options.push_back({std::move(move),value});
        };
        for(float cm:{1.5f,3.f,5.f,8.f,11.f}){
            propose(peak.normal*cm);
            for(int i=-1;i<=1;++i)for(int j=-1;j<=1;++j)for(int k=-1;k<=1;++k){
                if(i==0&&j==0&&k==0)continue;
                propose(unit(V3{float(i),float(j),float(k)})*cm);
            }
        }
        // Neighbors can only influence the choice between viable moves.
        if(options.empty())return 0;
        float baseline=0;
        for(int j=-width;j<=width;++j){
            auto& s=interval[radius+j];
            if(j)state(f+j,s,true);
            baseline+=s.hit.loss;
        }
        std::sort(options.begin(),options.end(),[](auto& a,auto& b){return a.score<b.score;});
        float best=baseline;
        int chosen=-1;
        for(int i=0;i<std::min(16,int(options.size()));++i){
            float score=options[i].score;
            for(int j=1;j<=width&&score<best;++j)for(int k:{-j,j})
                score+=cost(interval[radius+k],f+k,options[i].move,kernel(k),moved,trial,best);
            if(score<best){best=score;chosen=i;}
        }
        if(chosen<0)return 0;
        for(int j=-width;j<=width;++j)for(int k=0;k<n;++k){
            V3 v=options[chosen].move[k]*kernel(j);
            if(dot(v,v)<1.e-14f)continue;
            auto& q=x[(f+j)*n+k];q=unit(rotation(v)*q);
        }
        return 1;
    }
    template<class Report> void run(int passes,int threads,Report report){
        const int pad=fade+radius+12;
        // state(f) reads the smoothed pose at f-1..f+1. A rejected window
        // can only change when a pose in its full input range changes.
        vector<Hit> hit(d.frames);
        vector<unsigned char> dirty(d.frames,1),rejected(d.frames);
        for(int pass=0;pass<passes;++pass){
            if(pass==3)std::fill(rejected.begin(),rejected.end(),uint8_t{0});
            width=pass<3?radius:7;
            int total=0;
            for(bool peer:{false,true}){
                if(peer&&d.peer<0)continue;
                const unsigned char side=peer?2:1;
                vector<State> states(threads);
                parallelFrames(pad,d.frames-pad,threads,[&](int f,int w){
                    if(!dirty[f])return;
                    state(f,states[w],false);
                    hit[f]=states[w].hit;
                    dirty[f]=0;
                });
                vector<int> centers;
                auto depth=[&](int f){return peer?hit[f].peer.depth:hit[f].own.depth;};
                for(int f=pad;f<d.frames-pad;++f)if(depth(f)>.95f){
                    bool peak=true;
                    for(int g=f-3;g<=f+3;++g)if(depth(g)>depth(f))peak=false;
                    if(peak)centers.push_back(f);
                }
                // Concurrent neighborhoods never read one another's updates.
                int changed=0;
                while(!centers.empty()){
                    int last=-d.frames;
                    vector<int> active,rest;
                    for(int f:centers){
                        if(f-last>2*radius+2){active.push_back(f);last=f;}
                        else rest.push_back(f);
                    }
                    vector<unsigned char> applied(active.size());
                    parallelFrames(0,int(active.size()),threads,[&](int i,int){
                        int f=active[i];
                        if(!(rejected[f]&side))applied[i]=static_cast<unsigned char>(correct(f,peer));
                    });
                    for(size_t i=0;i<active.size();++i){
                        const int f=active[i];
                        if(!applied[i]){
                            rejected[f]|=side;
                            continue;
                        }
                        ++changed;
                        std::fill(dirty.begin()+f-width-1,dirty.begin()+f+width+2,uint8_t{1});
                        std::fill(rejected.begin()+f-2*width-1,rejected.begin()+f+2*width+2,uint8_t{0});
                    }
                    centers.swap(rest);
                }
                std::cout<<"contact moves "<<pass<<" peer "<<peer<<" "<<changed<<std::endl;
                total+=changed;
            }
            report(pass+1);
            if(!total&&width<radius)break;
        }
    }
};
}
