#pragma once
#include "DrapeInput.hpp"
namespace drape {
// Convert the common hip frame back to the player's incoming local rotations.
// This is the projection and entry/exit envelope from mmd.20/project.py and
// transition.py. There is no older WSK residual to undo on a fresh import.
inline Q parentWorld(const SolveData& d,int f,int i,const Q* pose){
    int b=d.parent[d.ids[i]];
    int k=d.lookup[b];
    return (k<0?d.skin[f*d.rig+b].rot:inverse(d.frame[f].inverseHip)*pose[k])*d.restQ[b];
}
inline void chooseEnvelope(const SolveData& d,vector<Q>& delta,bool reverse){
    const int n=d.width;
    vector<Q> applied(n),trial(size_t(32)*n),accepted;
    vector<V3> previous(d.samples.size()),velocity(d.samples.size());
    float speedLimit=3.6f,impulseLimit=1.25f;
    for(float ticks:{16.8f,15.f,13.f,12.f,11.f,10.f,9.f,8.f,7.f}){
        float speed=0,impulse=0;
        for(int t=0;t<32;++t){
            const int f=reverse?d.frames-1-t:t;
            const float weight=smooth_weight((t/60.f-.18f)/.20f);
            const float u=std::clamp((t-.18f*60)/ticks,0.f,1.f);
            const float low=std::min(u,.24f),high=std::max(u-.76f,0.f);
            const float soft=((low*low-high*high)/.48f+std::max(u-.24f,0.f))/.76f;
            float maxAngle=0;
            for(int i=0;i<n;++i)maxAngle=std::max(maxAngle,length(logRotation(delta[f*n+i])));
            const float cap=std::max(1.f,2.16f/std::max(1.e-6f,maxAngle));
            const float amount=std::min(cap,soft/std::max(1.e-6f,weight));
            for(int i=0;i<n;++i){
                auto& correction=trial[t*n+i];
                correction=rotation(logRotation(delta[f*n+i])*amount);
                const auto local=d.own.incoming[f*n+i]*slerp(Q{},correction,weight);
                applied[i]=unit(d.frame[f].inverseHip*parentWorld(d,f,i,applied.data())*local*inverse(d.restQ[d.ids[i]]));
            }
            for(size_t k=0;k<previous.size();++k){
                auto p=d.position(k,f,applied.data());
                const auto v=p-previous[k];
                if(t>=11&&t<=29)speed=std::max(speed,length(v));
                if(t>=11&&t<=30)impulse=std::max(impulse,length(v-velocity[k]));
                previous[k]=p;
                velocity[k]=v;
            }
        }
        if(accepted.empty()){
            speedLimit=std::max(speedLimit,speed);
            impulseLimit=std::max(impulseLimit,impulse);
        }
        if(speed<=speedLimit&&impulse<=impulseLimit)accepted=trial;
    }
    for(int t=0;t<32;++t){
        const int f=reverse?d.frames-1-t:t;
        std::copy_n(accepted.data()+t*n,n,delta.data()+f*n);
    }
}
inline vector<Q> project(const SolveData& d,vector<Q> x){
    const int n=d.width,last=d.frames-1;
    for(int f=0;f<fade+3;++f){
        std::copy_n(x.data()+(fade+3)*n,n,x.data()+f*n);
        std::copy_n(x.data()+(last-fade-3)*n,n,x.data()+(last-f)*n);
    }
    vector<Q> smoothed=x,next=x;
    for(int pass=0;pass<20;++pass){
        // Only the first and last 35 samples consume this wider filter.
        for(int f=0;f<=last;++f){
            if(std::min(f,last-f)>fade+32)continue;
            for(int i=0;i<n;++i){
                const int j=f*n+i;
                const auto a=smoothed[f?j-n:j],b=smoothed[j],c=smoothed[f<last?j+n:j];
                next[j]=slerp(b,slerp(a,c,.5f),.5f);
            }
        }
        smoothed.swap(next);
    }
    for(int f=0;f<=last;++f){
        const float w=smooth_weight(float(fade+12-std::min(f,last-f))/9.f);
        for(int i=f*n;i<(f+1)*n;++i)next[i]=slerp(x[i],smoothed[i],w);
    }
    for(int f=0;f<=last;++f)for(int j=f*n;j<(f+1)*n;++j)
        x[j]=slerp(next[j],slerp(next[f?j-n:j],next[f<last?j+n:j],.5f),.5f);
    for(int f=0;f<=last;++f)for(int i=0;i<n;++i){
        const int j=f*n+i;
        const auto world=inverse(d.frame[f].inverseHip)*x[j]*d.restQ[d.ids[i]];
        const auto local=inverse(parentWorld(d,f,i,x.data()+f*n))*world;
        next[j]=unit(inverse(d.own.incoming[j])*local);
    }
    chooseEnvelope(d,next,false);
    chooseEnvelope(d,next,true);
    return next;
}
} // namespace drape
