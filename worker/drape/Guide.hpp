#pragma once
#include "Contact.hpp"

namespace drape {
// Native guide for the mmd.20 angular solve. Sample each material column
// at its rig's segment lengths, replacing the old external Blender point cache.
inline Q swing(V3 a,V3 b){
    const auto v=cross(a,b);
    return unit(Q{v.x,v.y,v.z,1+dot(a,b)});
}
inline void guideColumns(SolveData& d){
    const int first=fade,last=d.frames-fade-1;
    constexpr int steps=6;
    constexpr float dt=1.f/(60*steps);
    for(int chain=0;chain<d.chains;++chain){
        const int begin=d.root[chain],end=d.tip[chain];
        const int n=end-begin+1;
        if(n<2)continue;
        const int* bone=d.ids.data()+begin;
        vector<float> span(n-1);
        vector<V3> p(n),prev(n),sample(size_t(d.frames)*(n-1));
        float total=0;
        for(int i=0;i<n;++i){
            if(i)total+=span[i-1]=length(d.bind[bone[i]]-d.bind[bone[i-1]]);
            p[i]=prev[i]=d.own.point(first,bone[i]);
        }
        if(total<1.e-4f)continue;
        // Warm up at the first settled pose. Neither idle placement nor the
        // last frame of a previous loop becomes an initial velocity.
        for(int f=first-48;f<=last;++f){
            const int t=std::max(f,first);
            const auto& frame=d.frame[t];
            const auto anchor=d.own.point(t,bone[0]),prior=p[0];
            for(int sub=1;sub<=steps;++sub){
                p[0]=prior+(anchor-prior)*(float(sub)/steps);
                for(int i=1;i<n;++i){
                    const V3 x=p[i];
                    p[i]=x+(x-prev[i])*.981f+V3{0,0,-981.f*dt*dt};
                    prev[i]=x;
                }
                for(int iter=0;iter<4;++iter){
                    for(int i=1;i<n;++i){
                        auto delta=p[i]-p[i-1];
                        auto correction=delta-unit(delta)*span[i-1];
                        if(i>1){correction=correction*.5f;p[i-1]=p[i-1]+correction;}
                        p[i]=p[i]-correction;
                    }
                }
                for(int i=1;i<n;++i){
                    V3 local=rotate(frame.inverseHip,p[i]-frame.hip);
                    for(const auto* body:{&frame.own,&frame.peer}){
                        auto hit=nearest(*body,local,.7f);
                        if(hit.gap<.7f)local=local+unit(hit.normal)*(.7f-hit.gap);
                    }
                    if(d.stage&&frame.height(local)<0)local=local-frame.up*frame.height(local);
                    p[i]=frame.hip+rotate(inverse(frame.inverseHip),local);
                }
            }
            if(f>=first)for(int i=1;i<n;++i)sample[f*(n-1)+i-1]=p[i]-p[i-1];
        }
        // The weights and rejection of folded columns follow mmd.20/reference.py.
        const float longPanel=smooth_weight((total-15.f)/45.f);
        V3 radial=d.bind[bone[n-1]]-d.bind[d.own.hip];
        radial.z=0;
        const V3 neutral=unit(V3{0,0,-1}+unit(radial)*.17f);
        float arc=0;
        for(int j=0;j<n-1;++j){
            arc+=span[j];
            if(span[j]<1.e-4f)continue;
            const float depth=arc/total;
            const V3 shape=unit(d.bind[bone[j+1]]-d.bind[bone[j]]);
            for(int f=0;f<d.frames;++f){
                V3 strip{};
                constexpr float filter[5]={1,4,6,4,1};
                for(int k=-2;k<=2;++k)
                    strip=strip+sample[std::clamp(f+k,first,last)*(n-1)+j]*(filter[k+2]/16.f);
                const V3 direction=rotate(d.frame[f].inverseHip,unit(strip));
                const Q target=slerp(swing(neutral,direction),swing(shape,direction),.76f+.14f*longPanel);
                float reliable=smooth_weight((length(strip)/span[j]-.19f)/.57f)
                    *smooth_weight((1.03f+dot(direction,neutral))/.72f);
                reliable*=1.f-(.76f-.23f*longPanel)*smooth_weight((unit(strip).z+.08f)/.89f);
                const float w=(.41f+.43f*longPanel+(.39f-.10f*longPanel)*smooth_weight((depth-.13f)/.53f))*reliable;
                int index=f*d.width+begin+j;
                d.guide[index]=slerp(d.start[index],target,std::clamp(w,0.f,1.f));
            }
        }
        for(int f=0;f<d.frames;++f)d.guide[f*d.width+end]=d.guide[f*d.width+end-1];
    }
}
} // namespace drape
