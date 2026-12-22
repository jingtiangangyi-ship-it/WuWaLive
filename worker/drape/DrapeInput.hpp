#pragma once
#include <algorithm>
#include <cassert>
#include <bit>
#include <emmintrin.h>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>
#include <array>
#include <thread>
#include <atomic>
#include <chrono>
#include <map>
#include "WuWaLivePoseMath.hpp"
#include "WuWaLiveSdfCloth.hpp"

namespace drape {
using namespace wuwa_live_pose;
namespace sdf=wuwa_live_sdf;
using Limb=sdf::RuntimeLimbSeg;
using std::vector;
namespace fs=std::filesystem;
constexpr int fade=23;
// A folded frame can take much longer than a free one. Distribute independent
// frames as workers become free, and finish the full pass before the next one.
template<class Job> void parallelFrames(int first,int end,int threads,Job job){
    threads=std::min(threads,end-first);
    if(threads<=0)return;
    std::atomic<int> cursor{first};
    auto work=[&](int w){
        for(;;){
            int f=cursor.fetch_add(1,std::memory_order_relaxed);
            if(f>=end)break;
            job(f,w);
        }
    };
    vector<std::thread> workers;
    for(int w=1;w<threads;++w)workers.emplace_back(work,w);
    work(0);
    for(auto& worker:workers)worker.join();
}

inline V3 logRotation(Q a){
    const V3 v{a.x,a.y,a.z};
    float s=length(v);
    if(s<1e-7f)return {};
    return v*(std::copysign(2.f,a.w)*std::atan2(s,std::abs(a.w))/s);
}
inline Q rotation(V3 a){
    const float len=length(a);
    if(len<1e-7f)return {};
    const float k=std::sin(len*.5f)/len;
    return {a.x*k,a.y*k,a.z*k,std::cos(len*.5f)};
}
inline V3 limited(V3 a,float maxLen){
    float l2=dot(a,a);
    return l2>maxLen*maxLen?a*(maxLen/std::sqrt(l2)):a;
}
// SSE2 is part of the x64 baseline. Each lane follows the scalar rotate()
// expression, including both cross products and the original add order.
inline __m128 packed(V3 v){return _mm_set_ps(0.f,v.z,v.y,v.x);}
inline __m128 yzx(__m128 v){return _mm_shuffle_ps(v,v,_MM_SHUFFLE(3,0,2,1));}
inline __m128 zxy(__m128 v){return _mm_shuffle_ps(v,v,_MM_SHUFFLE(3,1,0,2));}
inline __m128 turn(Q q,__m128 v){
    auto rot=std::bit_cast<__m128>(q);
    auto left=yzx(rot),right=zxy(rot);
    auto product=[&](__m128 p){
        return _mm_sub_ps(_mm_mul_ps(left,zxy(p)),_mm_mul_ps(right,yzx(p)));
    };
    auto half=product(v);
    auto twice=_mm_add_ps(half,half);
    auto w=_mm_shuffle_ps(rot,rot,_MM_SHUFFLE(3,3,3,3));
    return _mm_add_ps(_mm_add_ps(v,_mm_mul_ps(twice,w)),product(twice));
}
struct Skinning{Q rot;V3 translation;};
struct Joint{V3 position;Q rot;};
struct Vertex {V3 pos,normal;uint16_t bone[4]{};float weight[4]{};};
struct Term {int node; V3 arm;};
struct Influence {int bone;float weight;};
struct Sample {
    V3 rest;
    float allow;
    vector<Term> terms;
    vector<Influence> skin;
    V3 referencePoint(const Skinning* skinning)const{
        V3 p{};
        for(auto [b,w]:skin){
            const auto& a=skinning[b];
            p=p+(rotate(a.rot,rest)+a.translation)*w;
        }
        return p;
    }
};
struct Body {
    std::array<Limb,6> segments{};
    // Upper radius of each pair of adjacent polar slices. The surface used
    // for the final distance and normal still uses all 16 angular bins.
    std::array<std::array<float,sdf::kSlicesThigh>,6> radius{};
    struct SegmentBounds {__m128 lo,hi;};
    std::array<SegmentBounds,6> bounds{};
    __m128 lo{},hi{};
    void build(int id,const int* indices,const Joint* j,vector<Transform>& world){
        for(int k=0;k<8;++k){
            auto& t=world[indices[k]];
            t.position=j[k].position;
            t.rotation=j[k].rot;
        }
        build(id,world);
    }
    void build(int id,const vector<Transform>& world){
        if(sdf::build_limb_segs(segments.data(),world.data(),id)!=6)throw std::runtime_error("Invalid leg profile");
        lo=hi=packed(segments[0].a);
        for(size_t i=0;i<segments.size();++i){
            const auto& s=segments[i];
            const auto end=s.a+s.axis*s.seg_len;
            float widest=0;
            for(int k=0;k<s.n_slices-1;++k){
                const auto row=s.grid+k*sdf::kAngBins;
                const auto high=*std::max_element(row,row+2*sdf::kAngBins);
                radius[i][k]=float(high)*(16.f/255.f)+.001f;
                widest=std::max(widest,radius[i][k]);
            }
            // Radial distance plus the axial excess bounds the distance
            // to the finite segment. Include rounding margin at both ends.
            const auto a=packed(s.a),b=packed(end),r=_mm_set1_ps(widest);
            bounds[i]={_mm_sub_ps(_mm_min_ps(a,b),r),_mm_add_ps(_mm_max_ps(a,b),r)};
            lo=_mm_min_ps(lo,bounds[i].lo);
            hi=_mm_max_ps(hi,bounds[i].hi);
        }
    }
    float distance(V3 p)const{
        return sdf::eval_limb_sdf(p,segments.data(),6);
    }
};
struct Frame {
    Body own,peer;
    Q inverseHip;
    V3 hip;
    V3 up;
    float height(V3 local) const {return hip.z+dot(up,local);}
};

#include "Track.inl"
    // With each bone orientation represented in a common frame, a vertex
    // is affine in the rotations. Combine repeated ancestor contributions.
    void loadSamples(const Body& rest){
        std::map<std::array<int,3>,int> cells;
        for(const auto& v:profile.cloth){
            Sample p;
            p.rest=v.pos;
            p.allow=std::min(.65f,rest.distance(v.pos));
            vector<V3> sum(width);
            for(int k=0;k<4;++k){
                if(v.weight[k]<=0)continue;
                int bone=int(v.bone[k]);
                p.skin.push_back({bone,v.weight[k]});
                V3 child=v.pos;
                for(int b=bone;b>=0&&lookup[b]>=0;b=parent[b]){
                    int slot=lookup[b];
                    sum[slot]=sum[slot]+(child-bind[b])*v.weight[k];
                    child=bind[b];
                }
            }
            for(int j=0;j<width;++j)if(dot(sum[j],sum[j])>1e-9f)p.terms.push_back({j,sum[j]});
            std::array<int,3> cell{int(std::floor(v.pos.x*.8f)),int(std::floor(v.pos.y*.8f)),int(std::floor(v.pos.z*.8f))};
            if(cells.emplace(cell,int(samples.size())).second)active.push_back(int(samples.size()));
            samples.push_back(std::move(p));
        }
        assert(!samples.empty());
        std::cout<<"model "<<model<<" frames "<<frames<<" nodes "<<width<<" samples "<<active.size()<<"/"<<samples.size()<<std::endl;
    }
    // The incoming skinned vertex in hip space is fixed throughout a block.
    // Keep the per-term additions in their original order for bitwise replay.
    vector<V3> reference;
    void prepareReference(int threads){
        const size_t stride=samples.size();
        reference.resize(size_t(frames)*stride);
        parallelFrames(0,frames,threads,[&](int f,int){
            const auto& a=frame[f];
            const auto* pose=skin.data()+size_t(f)*rig;
            for(size_t j=0;j<stride;++j)
                reference[f*stride+j]=rotate(a.inverseHip,samples[j].referencePoint(pose)-a.hip);
        });
    }
    V3 position(size_t j,int f,const Q* x) const {
        const auto& p=samples[j];
        auto result=packed(reference[f*samples.size()+j]);
        const auto* origin=start.data()+f*width;
        for(const auto& term:p.terms){
            auto arm=packed(term.arm);
            int i=term.node;
            result=_mm_add_ps(result,_mm_sub_ps(turn(x[i],arm),turn(origin[i],arm)));
        }
        auto values=std::bit_cast<std::array<float,4>>(result);
        return {values[0],values[1],values[2]};
    }
};
} // namespace drape
