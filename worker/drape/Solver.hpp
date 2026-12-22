#pragma once
// Angular and temporal contact solve from mmd.20. In-memory I/O and progress only.
#include "Contact.hpp"
#include "SurfaceFit.hpp"

namespace drape {
// Linearize contact and excess stretch. Unloaded folds have no rest-angle spring.
struct Gradient {int index; V3 j;};
struct Row {int begin,end; float depth,softness,inverse,lambda;};
struct Scratch {
    vector<Gradient> grad;
    vector<Row> rows;
    vector<V3> change,position,arms;
    MeshScratch mesh;
    explicit Scratch(int width):change(width){}
    void add(const vector<Term>& terms,const Q* x,V3 normal,float depth,float softness){
        int start=int(grad.size());
        float d=0;
        for(auto [i,arm]:terms){
            V3 j=cross(rotate(x[i],arm),normal);
            d+=dot(j,j);
            grad.push_back({i,j});
        }
        if(d>1.e-5f)rows.push_back({start,int(grad.size()),depth,softness,1.f/(d+softness),0.f});
    }
    void midpoint(const Sample& a,const Sample& b,const Q* x,V3 normal,float depth,float softness){
        int start=int(grad.size());
        float d=0;
        auto i=a.terms.begin(),j=b.terms.begin();
        while(i!=a.terms.end()||j!=b.terms.end()){
            int index;
            V3 arm;
            if(j==b.terms.end()||(i!=a.terms.end()&&i->node<j->node)){
                index=i->node;arm=i->arm;++i;
            }else if(i==a.terms.end()||j->node<i->node){
                index=j->node;arm=j->arm;++j;
            }else{
                index=i->node;arm=i->arm+j->arm;++i;++j;
            }
            V3 g=cross(rotate(x[index],arm*.5f),normal);
            d+=dot(g,g);
            grad.push_back({index,g});
        }
        if(d>1.e-5f)rows.push_back({start,int(grad.size()),depth,softness,1.f/(d+softness),0.f});
    }
    void pressure(const SolveData& d,const CollisionFit& fit,const Q* x,int f){
        mesh.refit(fit.tree,position);
        mesh.project(fit,d,position,f,false);
        mesh.project(fit,d,position,f,true);
        arms.resize(d.width);
        vector<Term> terms;
        for(size_t j=0;j<mesh.pressure.size();++j){
            auto h=mesh.pressure[j];
            if(h.depth<=-.4f)continue;
            float limit=0;
            std::fill(arms.begin(),arms.end(),V3{});
            for(int i=0;i<3;++i){
                const auto& p=d.samples[fit.tree.faces[j][i]];
                float w=coord(h.bary,i);
                limit+=w*p.allow;
                for(auto [k,r]:p.terms)arms[k]=arms[k]+r*w;
            }
            terms.clear();
            for(int i=0;i<d.width;++i)
                if(dot(arms[i],arms[i])>1.e-10f)terms.push_back({i,arms[i]});
            float depth=h.depth+(h.partner?0.f:std::clamp(limit-.3f,-.8f,0.f));
            add(terms,x,h.direction,depth,h.partner?1.f:2.5f);
        }
    }
    void limitBend(int child,int parent,const Q* x,float limit){
        V3 rel=logRotation(x[child]*inverse(x[parent]));
        float current=length(rel);
        if(current<limit-.52f)return;
        V3 n=unit(rel);
        int start=int(grad.size());
        grad.push_back({child,n*(-1.f)});
        grad.push_back({parent,n});
        const float softness=.045f;
        rows.push_back({start,start+2,current-limit,softness,1.f/(2+softness),0});
    }
    void project(Row& row){
        float e=row.depth-row.softness*row.lambda;
        for(int j=row.begin;j<row.end;++j)e-=dot(change[grad[j].index],grad[j].j);
        float delta=std::max(-row.lambda,e*row.inverse);
        if(std::abs(delta)<1.e-7f)return;
        row.lambda+=delta;
        for(int j=row.begin;j<row.end;++j){
            auto [i,n]=grad[j];
            change[i]=change[i]+n*delta;
        }
    }
    void sweep(int passes,int folds){
        for(int p=0;p<passes;++p){
            if(p%2)for(auto it=rows.rbegin();it!=rows.rend();++it)project(*it);
            else for(auto& row:rows)project(row);
            for(int i=folds;i<int(rows.size());++i)project(rows[i]);
        }
    }
};

struct Solver {
    const SolveData& d;
    vector<Edge> edges;
    CollisionFit fit;
    vector<Q> x,next;
    vector<V3> err;
    Solver(const SolveData& data):d(data),edges(loadEdges(d)),fit(d),x(d.start),next(d.start),err(d.start.size()){}
    int constraints(int f,int pass,Scratch& temp,bool drapeOnly=false){
        const int first=f*d.width;
        const auto& frame=d.frame[f];
        auto current=x.data()+first;
        auto& v=temp.change;
        temp.rows.clear();temp.grad.clear();
        for(int j=0;j<d.width;++j){
            int i=first+j;
            if(pass>=24){
                v[j]={};
                continue;
            }
            V3 mean{};
            for(int k=-3;k<=3;k++)mean=mean+err[std::clamp(f+k,fade,d.frames-fade-1)*d.width+j]*float(4-std::abs(k));
            float memory=pass<3?.46f:pass<7?.64f:.76f;
            const Q desired=unit(rotation(mean*(memory/16.f))*d.guide[i]);
            v[j]=limited(logRotation(desired*inverse(current[j])),.24f);
        }
        temp.position.resize(d.samples.size());
        for(size_t j=0;j<d.samples.size();++j)
            temp.position[j]=d.position(j,f,current);
        for(const auto& e:edges){
            V3 arm=temp.position[e.b]-temp.position[e.a];
            float len=length(arm);
            float limit=e.limit*(pass<24||drapeOnly?1.f:1.18f);
            if(e.resistant&&len>limit*.91f)temp.add(e.terms,current,arm*(1.f/len),len-limit,105.f);
            if(len<3.2f)continue;
            const Sample& a=d.samples[e.a];
            const Sample& b=d.samples[e.b];
            V3 mid=(temp.position[e.a]+temp.position[e.b])*.5f;
            Contact ours=nearest(frame.own,mid,1.8f);
            if(ours.gap<1.8f)temp.midpoint(a,b,current,ours.normal,.5f*(a.allow+b.allow)+.25f-ours.gap,2.f);
            Contact peer=nearest(frame.peer,mid,2.f);
            if(peer.gap<2.f)temp.midpoint(a,b,current,peer.normal,1.1f-peer.gap,1.f);
        }
        for(size_t index=0;index<d.samples.size();++index){
            const auto& p=d.samples[index];
            V3 point=temp.position[index];
            // A one-sided support plane. Waist, body and dance stay fixed.
            // Tangential motion and unloaded folds are unconstrained.
            if(d.stage){
                const float h=frame.height(point);
                if(h<3.f)temp.add(p.terms,current,frame.up,.55f-h,3.f);
            }
            Contact a=nearest(frame.own,point,3.8f);
            if(a.gap<3.8f)temp.add(p.terms,current,a.normal,p.allow+.25f-a.gap,1.5f);
            Contact b=nearest(frame.peer,point,4.3f);
            if(b.gap<4.3f)temp.add(p.terms,current,b.normal,.95f-b.gap,1.f);
        }
        if(pass>=16)temp.pressure(d,fit,current,f);
        int folds=int(temp.rows.size());
        for(int j=0;j<d.width;++j){
            int parent=d.lookup[d.parent[d.ids[j]]];
            if(parent>=0)temp.limitBend(j,parent,current,52.f*radians);
        }
        return folds;
    }
    void solveFrame(int f,int pass,Scratch& temp){
        int folds=constraints(f,pass,temp);
        const int first=f*d.width;
        auto current=x.data()+first;
        auto& v=temp.change;
        temp.sweep(10,folds);
        if(pass>=36){
            // Bound the last contact impulse in physical displacement units.
            // Identical angle corrections can move a long hem several times
            // farther than a short one.
            float max2=0;
            for(int j:d.active){
                V3 diff{};
                for(auto [node,arm]:d.samples[j].terms)
                    diff=diff+cross(v[node],rotate(current[node],arm));
                max2=std::max(max2,dot(diff,diff));
            }
            if(max2>25.f){
                float scale=5.f/std::sqrt(max2);
                for(auto& u:v)u=u*scale;
            }
        }
        for(int j=0;j<d.width;++j){
            const int i=first+j;
            const float fraction=pass<3?.76f:pass<24?.57f:.40f;
            Q candidate=unit(rotation(limited(v[j],pass<24?.24f:.10f)*fraction)*current[j]);
            // Let adjacent times share the adjustment now, while subsequent
            // passes can still resolve collisions introduced by that sharing.
            V3 temporal{};
            for(int k=-2;k<=2;++k)if(k){
                Q other=x[std::clamp(f+k,fade,d.frames-fade-1)*d.width+j];
                temporal=temporal+logRotation(other*inverse(candidate))*float(3-std::abs(k));
            }
            next[i]=unit(rotation(temporal*((pass<24?.34f:pass<30?.24f:pass<36?.06f:.014f)/6.f))*candidate);
        }
        // Project the small non-linear remainder on both sides of a fold.
        for(int j=1;j<d.width;++j){
            int parent=d.lookup[d.parent[d.ids[j]]];
            if(parent<0)continue;
            Q& a=next[first+parent];
            Q& b=next[first+j];
            V3 r=logRotation(b*inverse(a));
            float angle=length(r);
            if(angle>56*radians){
                V3 reduction=r*((angle-56*radians)/angle);
                a=unit(rotation(reduction*.38f)*a);
                b=unit(rotation(reduction*(-.62f))*b);
            }
        }
    }
    // A leg fully threaded through a strip can be a stationary point of a
    // nearest-distance solve. Only consider another path when the ACTUAL
    // material triangles cross an elevated thigh's centerline.
    bool threaded(const Limb& leg,const vector<V3>& pos)const{
        for(auto [ia,ib,ic]:fit.mine.panels){
            V3 a=pos[ia],b=pos[ib]-a,c=pos[ic]-a;
            V3 n=cross(b,c);
            float denom=dot(n,leg.axis);
            if(std::abs(denom)<1.e-5f)continue;
            float axis=dot(n,a-leg.a)/denom;
            if(axis<2.f||axis>leg.seg_len)continue;
            V3 p=leg.a+leg.axis*axis-a;
            float u=dot(cross(p,c),leg.axis)/denom;
            float v=dot(cross(b,p),leg.axis)/denom;
            if(u>=0&&v>=0&&u+v<=1)return true;
        }
        return false;
    }
    void unthread(int f,Scratch& temp){
        const auto& frame=d.frame[f];
        auto q=x.data()+f*d.width;
        auto& pos=temp.position;
        for(int k:{0,3}){
            auto& leg=frame.own.segments[k];
            auto& rest=d.neutral.segments[k];
            float cosine=dot(leg.axis,rest.axis);
            if(cosine>.77f)continue;
            pos.resize(d.samples.size());
            auto deform=[&]{
                for(size_t i=0;i<pos.size();++i)pos[i]=d.position(i,f,q);
            };
            deform();
            if(!threaded(leg,pos))continue;
            V3 up=unit(leg.axis*cosine-rest.axis);
            V3 front=unit(leg.axis-rest.axis*cosine);
            V3 crosswise=unit(cross(up,leg.axis));
            vector<int> free;
            for(int j:d.active){
                const auto& p=d.samples[j];
                V3 a=p.rest-rest.a;
                float h=dot(a,rest.axis);
                if(h< -4.f||h>leg.seg_len+3.f||dot(a,front)<1.f)continue;
                free.push_back(j);
            }
            for(int iter=0;iter<14;++iter){
                temp.grad.clear();temp.rows.clear();
                std::fill(temp.change.begin(),temp.change.end(),V3{});
                for(int j:free){
                    const auto& p=d.samples[j];
                    V3 arm=pos[j]-leg.a;
                    float lateral=dot(arm,crosswise);
                    float h=dot(arm,leg.axis);
                    float height=dot(arm,up);
                    if(h<1.f||h>leg.seg_len+2.f||std::abs(lateral)>10.f)continue;
                    float radius=8.8f-3.5f*std::clamp(h*leg.inv_len,0.f,1.f);
                    if(std::abs(lateral)>radius+1.f)continue;
                    float top=std::sqrt(std::max(.01f,radius*radius-lateral*lateral));
                    float need=top-height;
                    if(need<-.5f)continue;
                    V3 n=up+crosswise*(lateral/std::max(5.f,top));
                    temp.add(p.terms,q,n,std::min(5.f,need),6.f);
                }
                if(temp.rows.empty())break;
                for(const auto& e:edges)if(e.resistant){
                    V3 arm=pos[e.b]-pos[e.a];
                    float len=length(arm);
                    if(len>e.limit)temp.add(e.terms,q,arm*(1.f/len),len-e.limit,65.f);
                }
                int folds=int(temp.rows.size());
                for(int j=0;j<d.width;++j){
                    int parent=d.lookup[d.parent[d.ids[j]]];
                    if(parent>=0)temp.limitBend(j,parent,q,52.f*radians);
                }
                temp.sweep(8,folds);
                for(int j=0;j<d.width;++j)
                    q[j]=unit(rotation(limited(temp.change[j],.2f)*.78f)*q[j]);
                deform();
            }
        }
    }
    float score(int f,const Q* candidate,float best)const {
        const auto& frame=d.frame[f];
        const Q* original=x.data()+f*d.width;
        float score=0;
        // Keep the temporal search local in pose as well as time. It only
        // reseeds an obstructed frame. The solve still follows its own guide.
        for(int i=0;i<d.width;++i){
            Q r=candidate[i]*inverse(original[i]);
            score+=12.f*(r.x*r.x+r.y*r.y+r.z*r.z);
        }
        for(int j:d.active){
            if(score>=best)return score;
            const Sample& p=d.samples[j];
            V3 y=d.position(j,f,candidate);
            float a=std::max(0.f,std::min(0.f,p.allow)-nearest(frame.own,y,.05f).gap);
            float b=std::max(0.f,-nearest(frame.peer,y,.05f).gap);
            score+=a*a+b*b;
            if(d.stage){
                float z=std::min(0.f,frame.height(y));
                score+=z*z;
            }
        }
        return score;
    }
    float pathCost(int f,const Q* q)const{
        float cost=score(f,q,1e9f);
        const auto& pose=d.frame[f].own;
        vector<V3> pos;
        for(int k:{0,3}){
            const Limb& leg=pose.segments[k];
            if(dot(leg.axis,d.neutral.segments[k].axis)>.77f)continue;
            if(pos.empty()){
                pos.resize(d.samples.size());
                for(size_t i=0;i<pos.size();++i)pos[i]=d.position(i,f,q);
            }
            // One whole thigh through a connected sheet outweighs a sparse
            // grazing contact even if neither touches the sampled vertices.
            if(threaded(leg,pos))cost+=1800.f;
        }
        return cost;
    }
    struct Proposal {
        int source,from;
        float cost;
        double total;
    };
    float transition(const Q* a,const Q* b)const{
        float sum=0,peak=0;
        for(int j=0;j<d.width;++j){
            Q r=a[j]*inverse(b[j]);
            float sq=r.x*r.x+r.y*r.y+r.z*r.z;
            sum+=sq;
            peak=std::max(peak,sq);
        }
        return (sum+2*peak)*160.f;
    }
    void choosePath(int threads,const vector<Q>& alt={}){
        // A frame-wise minimum may switch sides of the leg twice within a
        // few frames. Choose one continuous sequence of initialization poses.
        int start=fade,end=d.frames-fade;
        vector<vector<Proposal>> pool(d.frames);
        auto pose=[&](int f)->const Q* {return f>=d.frames?alt.data()+(f-d.frames)*d.width:x.data()+f*d.width;};
        parallelFrames(start,end,threads,[&](int f,int){
            pool[f].push_back({f,0,alt.empty()?score(f,pose(f),1.e9f):pathCost(f,pose(f)),0});
            if(!alt.empty()&&std::memcmp(pose(f),pose(f+d.frames),d.width*sizeof(Q)))
                pool[f].push_back({f+d.frames,0,pathCost(f,pose(f+d.frames)),0});
        });
        if(alt.empty()){
            vector<int> search(end);
            for(int f=start;f<end;++f)if(pool[f][0].cost>8.f)
                for(int g=std::max(start,f-4);g<=std::min(end-1,f+4);++g)search[g]=1;
            parallelFrames(start,end,threads,[&](int f,int){
                if(!search[f])return;
                float limit=std::max(120.f,pool[f][0].cost+50.f);
                for(int delta:{1,2,3,4,6,8,11,15,20,26,34})for(int g:{f-delta,f+delta}){
                    if(g<start||g>=end)continue;
                    float cost=score(f,pose(g),limit);
                    if(cost<limit)pool[f].push_back({g,0,cost,0});
                }
            });
        }
        for(int f=start;f<end;++f)for(auto& now:pool[f]){
            double best=f==start?0:1.e30;
            if(f>start){
                const auto& prev=pool[f-1];
                for(int k=0;k<int(prev.size());++k){
                    double value=prev[k].total+transition(pose(prev[k].source),pose(now.source));
                    if(value<best){best=value;now.from=k;}
                }
            }
            now.total=best+now.cost;
        }
        int k=0,changed=0,released=0;
        auto& tail=pool[end-1];
        for(int i=1;i<int(tail.size());++i)if(tail[i].total<tail[k].total)k=i;
        for(int f=end-1;f>=start;--f){
            auto item=pool[f][k];
            changed+=(item.source!=f);released+=(item.source>=d.frames);
            std::copy_n(pose(item.source),d.width,next.data()+f*d.width);
            k=item.from;
        }
        std::cout<<"path updated "<<changed<<" released "<<released<<std::endl;
        x.swap(next);
    }
    // Check both sides of a correction on the projected trajectory. A skirt
    // trapped between two legs can otherwise be made worse with every pass.
    void selectCorrection(const vector<Q>& previous,int threads){
        const int n=d.width,first=fade,end=d.frames-fade;
        struct Stats {float cost=0,step=0,bend=0;};
        vector<Stats> measures[2];
        vector<std::thread> workers;
        for(auto& a:measures)a.resize(d.frames);
        for(int w=0;w<threads;++w)workers.emplace_back([&,w]{
            vector<Q> q(n);
            for(int f=first+w;f<end;f+=threads){
                const int i=f*n;
                if(!std::memcmp(&x[i-n],&previous[i-n],3*n*sizeof(Q)))continue;
                for(int k=0;k<2;++k){
                    auto& m=measures[k][f];
                    const Q* frame=(k?x:previous).data()+i;
                    for(int j=0;j<n;++j){
                        q[j]=slerp(frame[j],slerp(frame[j-n],frame[j+n],.5f),.5f);
                        int parent=d.lookup[d.parent[d.ids[j]]];
                        if(parent<0)continue;
                        float excess=std::max(0.f,length(logRotation(q[j]*inverse(q[parent])))/radians-54.f);
                        m.cost+=.5f*excess*excess;
                    }
                    for(int j:d.active){
                        const auto& p=d.samples[j];
                        V3 y=d.position(j,f,q.data());
                        float a=std::max(0.f,std::min(.3f,p.allow)-nearest(d.frame[f].own,y,.3f).gap);
                        float b=std::max(0.f,.4f-nearest(d.frame[f].peer,y,.4f).gap);
                        m.cost+=a*a+2.f*b*b;
                        if(d.stage){
                            float z=std::min(0.f,d.frame[f].height(y)-.3f);
                            m.cost+=z*z;
                        }
                        V3 u{},v{};
                        for(auto [node,r]:p.terms){
                            V3 cur=rotate(frame[node],r);
                            u=u+cur-rotate(frame[node-n],r);
                            v=v+rotate(frame[node+n],r)-cur;
                        }
                        m.step=std::max(m.step,length(u));
                        m.bend=std::max(m.bend,length(v-u));
                    }
                }
            }
        });
        for(auto& worker:workers)worker.join();
        vector<float> accept(d.frames);
        for(int f=first;f<end;++f){
            float benefit=0,total=0,limit=1;
            for(int g=std::max(first,f-8);g<std::min(end,f+9);++g){
                auto a=measures[0][g],b=measures[1][g];
                float w=std::exp(-.5f*(f-g)*(f-g)/9.f);
                benefit+=w*(a.cost-b.cost);
                total+=w*(a.cost+b.cost);
                auto headroom=[](float oldValue,float newValue,float ceiling){
                    return std::clamp((std::max(ceiling,oldValue+.2f)-oldValue)/std::max(.001f,newValue-oldValue),0.f,1.f);
                };
                float safe=std::min(headroom(a.step,b.step,11.5f),headroom(a.bend,b.bend,3.5f));
                limit=std::min(limit,1.f-w*(1.f-safe));
            }
            accept[f]=limit*std::clamp(3.f*benefit/(total+1.f),0.f,1.f);
        }
        for(int f=first;f<end;++f){
            float w=(accept[f]*6+(accept[f-1]+accept[f+1])*4+accept[f-2]+accept[f+2])*(1.f/16.f);
            for(int i=f*n;i<(f+1)*n;++i)if(std::memcmp(&previous[i],&x[i],sizeof(Q)))x[i]=slerp(previous[i],x[i],w);
        }
    }
    // A correction in one time slice also moves adjacent samples. Account
    // for that coupling *inside* each inequality solve: a later contact
    // can retract an earlier impulse rather than discarding it in a blur.
    void spaceTime(int passes,int threads){
        auto before=x;
        const int first=fade,end=d.frames-fade,n=d.width;
        constexpr int radius=8;
        float weights[radius+1];
        for(int k=0;k<=radius;++k)weights[k]=std::exp(-.5f*k*k/(2.55f*2.55f));
        vector<int> selected(d.frames),folds(d.frames);
        vector<int> hit(d.frames);
        parallelFrames(first,end,threads,[&](int f,int){
            for(int j:d.active){
                const auto& p=d.samples[j];
                V3 y=d.position(j,f,x.data()+f*n);
                if(nearest(d.frame[f].own,y,.1f).gap>=std::min(0.f,p.allow)-.1f
                    &&nearest(d.frame[f].peer,y,.1f).gap>=-.1f
                    &&(!d.stage||d.frame[f].height(y)>=-.1f))continue;
                hit[f]=1;
                break;
            }
        });
        for(int f=first;f<end;++f)if(hit[f])
            for(int i=std::max(first,f-radius);i<std::min(end,f+radius+1);++i)selected[i]=1;
        vector<Scratch> scratch(threads,Scratch(n));
        vector<Scratch> cache(d.frames,Scratch(n));
        std::cout<<"time contact window "<<std::accumulate(selected.begin(),selected.end(),0)<<std::endl;
        for(int iter=0;iter<passes;++iter){
            parallelFrames(first,end,threads,[&](int f,int w){
                if(!selected[f])return;
                auto& c=cache[f];
                auto& temp=scratch[w];
                c.rows.swap(temp.rows);c.grad.swap(temp.grad);
                folds[f]=constraints(f,43,temp);
                c.rows.swap(temp.rows);c.grad.swap(temp.grad);
            });
            std::fill(err.begin(),err.end(),V3{});
            for(int step=0;step<10;++step)for(int t=first;t<end;++t){
                int f=step%2?end-1-(t-first):t;
                if(!selected[f])continue;
                auto& c=cache[f];
                V3* here=err.data()+f*n;
                std::copy_n(here,n,c.change.data());
                if(step%2)for(auto i=c.rows.rbegin();i!=c.rows.rend();++i)c.project(*i);
                else for(auto& row:c.rows)c.project(row);
                for(int i=folds[f];i<int(c.rows.size());++i)c.project(c.rows[i]);
                for(int j=0;j<n;++j){
                    V3 delta=c.change[j]-here[j];
                    if(dot(delta,delta)<1.e-14f)continue;
                    for(int g=std::max(first,f-radius);g<std::min(end,f+radius+1);++g)
                        err[g*n+j]=err[g*n+j]+delta*weights[std::abs(g-f)];
                }
            }
            for(int i=first*n;i<end*n;++i){
                if(dot(err[i],err[i])>1.e-16f)x[i]=unit(rotation(limited(err[i],.12f)*.36f)*x[i]);
            }
        }
        selectCorrection(before,threads);
    }
    V3 smoothImpulse(int i)const{
        const int n=d.width;
        return (err[i]*20+(err[i-n]+err[i+n])*15+(err[i-2*n]+err[i+2*n])*6
            +err[i-3*n]+err[i+3*n])*(1.f/64.f);
    }
    // Return only unused degrees of freedom to the simulated fabric.
    // No constraint is allowed to ask for extra lift in this stage.
    void releaseFree(int threads){
        const int n=d.width;
        vector<float> mobility(n);
        for(int k=0;k<d.chains;++k){
            float total=0;
            for(int i=d.root[k];i<d.tip[k];++i){
                total+=length(d.bind[d.ids[i+1]]-d.bind[d.ids[i]]);
                mobility[i]=total;
            }
            if(total<1.e-5f)continue; // A one-bone accessory has no downstream segment.
            mobility[d.tip[k]]=total;
            for(int i=d.root[k];i<=d.tip[k];++i){
                float u=std::clamp((mobility[i]/total-.4f)/.6f,0.f,1.f);
                mobility[i]=u*u*(3-2*u);
            }
        }
        const int begin=fade*n,end=(d.frames-fade)*n;
        std::fill(err.begin(),err.end(),V3{});
        for(int i=begin;i<end;++i)err[i]=logRotation(d.guide[i]*inverse(x[i]));
        vector<V3> allowed(x.size());
        // Follow the slow, hanging part of the difference, leaving rapid
        // leg deflections and collapsed proxy cells to the contact solver.
        for(int p=0;p<2;++p){
            for(int i=begin;i<end;++i)allowed[i]=smoothImpulse(i);
            err.swap(allowed);
        }
        vector<Scratch> scratch(threads,Scratch(n));
        parallelFrames(fade,d.frames-fade,threads,[&](int f,int w){
            auto& s=scratch[w];
            int folds=constraints(f,36,s,true);
            for(auto& r:s.rows)r.depth=std::min(0.f,r.depth);
            for(int j=0;j<n;++j)s.change[j]=limited(smoothImpulse(f*n+j)*(.60f*mobility[j]),.23f);
            s.sweep(12,folds);
            std::copy_n(s.change.begin(),n,allowed.data()+f*n);
        });
        err.swap(allowed);
        for(int i=begin;i<end;++i)allowed[i]=smoothImpulse(i);
        err.swap(allowed);
        for(int i=begin;i<end;++i)x[i]=unit(rotation(smoothImpulse(i))*x[i]);
    }
    template<class Report> void solve(int threads,Report report){
        auto t=std::chrono::steady_clock::now();
        vector<Scratch> scratch(threads,Scratch(d.width));
        vector<Q> alt,altNext;
        vector<int> active(d.frames);
        auto batch=[&](auto run){
            parallelFrames(fade,d.frames-fade,threads,[&](int f,int w){run(f,scratch[w]);});
        };
        // Guide, surface contact, alternate path, and two relaxation stages.
        for(int pass=0;pass<43;++pass){
            if(pass==16||pass==20||pass==24)choosePath(threads);
            if(pass==24){
                // Compare two fully relaxed contact solutions. Restrict
                // re-evaluation to frames reached by the local correction.
                alt=x;
                batch([&](int f,Scratch& temp){unthread(f,temp);});
                x.swap(alt);
                for(int f=fade;f<d.frames-fade;++f)
                    if(std::memcmp(x.data()+f*d.width,alt.data()+f*d.width,d.width*sizeof(Q)))
                        for(int g=std::max(fade,f-12);g<=std::min(f+12,d.frames-fade-1);++g)active[g]=1;
            }
            if(pass==30||pass==36){
                if(pass==30)choosePath(threads,alt);
                int smooth=pass==30?3:4;
                for(int blur=0;blur<smooth;++blur){
                    for(int i=fade*d.width;i<(d.frames-fade)*d.width;++i){
                        int f=i/d.width;
                        int prev=f>fade?i-d.width:i;
                        int after=f<d.frames-fade-1?i+d.width:i;
                        Q avg=slerp(x[prev],x[after],.5f);
                        next[i]=slerp(x[i],avg,.5f);
                    }
                    next.swap(x);
                }
                if(pass==36)releaseFree(threads);
            }
            if(pass<24)for(size_t i=0;i<x.size();++i)err[i]=logRotation(x[i]*inverse(d.guide[i]));
            batch([&](int f,Scratch& temp){solveFrame(f,pass,temp);});
            if(pass>=24&&pass<30){
                altNext=next;
                x.swap(alt);next.swap(altNext);
                batch([&](int f,Scratch& temp){if(active[f])solveFrame(f,pass,temp);});
                x.swap(alt);next.swap(altNext);alt.swap(altNext);
            }
            if(pass>=30){
                // Smooth the impulse, not the already smooth free trajectory.
                for(size_t i=0;i<x.size();++i)err[i]=logRotation(next[i]*inverse(x[i]));
                for(int i=fade*d.width;i<(d.frames-fade)*d.width;++i){
                    V3 r;
                    if(pass>=36){
                        r=err[i]*51+(err[i-d.width]+err[i+d.width])*45+(err[i-2*d.width]+err[i+2*d.width])*30
                            +(err[i-3*d.width]+err[i+3*d.width])*16+(err[i-4*d.width]+err[i+4*d.width])*5+(err[i-5*d.width]+err[i+5*d.width]);
                        r=r*(1.f/245.f);
                    }else r=smoothImpulse(i);
                    next[i]=unit(rotation(r)*x[i]);
                }
            }
            next.swap(x);
            report(pass+1);
            if((pass+1)%4==0)std::cout<<"iteration "<<pass+1<<" seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-t).count()<<std::endl;
        }
        spaceTime(6,threads);
        std::cout<<"solve seconds "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-t).count()<<std::endl;
    }
};
}
