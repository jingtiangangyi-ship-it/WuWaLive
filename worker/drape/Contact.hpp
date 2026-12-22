#pragma once
#include "DrapeInput.hpp"
namespace drape {
// Same polar leg surface as the player. Differentiate the two interpolated
// radii, with a bounded slope at the ends of the segment.
struct Contact {
    float gap=1000.f;
    V3 normal{};
};
inline Contact nearest(const Body& body,V3 p,float horizon) {
    Contact ret;
    if(!body.segments.front().grid)return ret;
    const auto point=packed(p),width=_mm_set1_ps(horizon);
    const auto lower=_mm_sub_ps(point,width),upper=_mm_add_ps(point,width);
    auto outside=[&](__m128 lo,__m128 hi){
        return _mm_movemask_ps(_mm_or_ps(_mm_cmplt_ps(upper,lo),_mm_cmpgt_ps(lower,hi)));
    };
    if(outside(body.lo,body.hi))return ret;
    for(size_t index=0;index<body.segments.size();++index){
        if(outside(body.bounds[index].lo,body.bounds[index].hi))continue;
        const auto& s=body.segments[index];
        V3 v=p-s.a;
        float axial=dot(v,s.axis),t=axial*s.inv_len;
        if(t<-.18f||t>1.18f)continue;
        float pad=std::max(0.f,std::max(-axial,axial-s.seg_len));
        V3 radial=v-s.axis*axial;
        float r2=dot(radial,radial);
        if(r2>(16.f+horizon)*(16.f+horizon))continue;
        float fs=std::clamp(t,0.f,.9999f)*float(s.n_slices-1);
        int a=int(fs);
        const float r=std::sqrt(std::max(1.e-8f,r2));
        if(r+pad*1.15f>body.radius[index][a]+std::min(ret.gap,horizon))continue;
        fs-=float(a);
        float fa=(std::atan2(dot(radial,s.v),dot(radial,s.u))+3.14159265f)*(16.f/6.28318531f);
        const float bin=std::floor(fa);
        int b=int(bin)&15,c=(b+1)&15;
        fa-=bin;
        const auto* grid=s.grid+16*a;
        float r0=grid[b]+(grid[c]-grid[b])*fa;
        float r1=grid[16+b]+(grid[16+c]-grid[16+b])*fa;
        const float gap=r+pad*1.15f-(r0+(r1-r0)*fs)*(16.f/255.f);
        if(gap>=ret.gap||gap>=horizon)continue;
        float slope=t<0?-1.15f:t>1?1.15f:-(r1-r0)*(16.f/255.f)*float(s.n_slices-1)*s.inv_len;
        float tangent=((grid[c]-grid[b])*(1.f-fs)+(grid[16+c]-grid[16+b])*fs)*(16.f/255.f)*(16.f/6.28318531f)/std::max(1.f,r);
        V3 n=radial*(1.f/r);
        ret.gap=gap;
        ret.normal=n+s.axis*slope-cross(s.axis,n)*std::clamp(tangent,-1.f,1.f);
    }
    return ret;
}
// Only constrain material edges that exist on the input surface. A split
// panel, decorative gap or slit cannot transfer tension across empty space.
struct Edge {
    int a,b;
    float limit;
    bool resistant;
    vector<Term> terms;
};
vector<Edge> loadEdges(const SolveData& d){
    vector<Edge> result;
    for(auto [a,b]:d.profile.connections){
        const auto& x=d.samples.at(a);
        const auto& y=d.samples.at(b);
        const float length0=length(x.rest-y.rest);
        vector<V3> terms(d.width);
        for(auto [i,v]:x.terms)terms[i]=v;
        for(auto [i,v]:y.terms)terms[i]=terms[i]-v;
        Edge edge{a,b,1.39f*length0+.45f,false,{}};
        float reach=0;
        for(int i=0;i<d.width;++i){
            if(dot(terms[i],terms[i])<1.e-9f)continue;
            edge.terms.push_back({i,terms[i]});
            reach+=length(terms[i]);
        }
        auto outside=[&d](Influence w){return d.lookup[w.bone]<0;};
        edge.resistant=reach>edge.limit||std::any_of(x.skin.begin(),x.skin.end(),outside)
            ||std::any_of(y.skin.begin(),y.skin.end(),outside);
        if(!edge.resistant&&length0<3.2f)continue;
        result.push_back(std::move(edge));
    }
    std::cout<<"material edges "<<result.size()<<std::endl;
    return result;
}
}
