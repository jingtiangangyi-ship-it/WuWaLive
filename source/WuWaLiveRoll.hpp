#pragma once
#include "WuWaLiveLimbBind.hpp"
namespace wuwa_live_dance {
using namespace wuwa_live_pose;
inline float axialDegrees(Q q,V3 axis){
    return std::remainder(2.f*std::atan2(dot({q.x,q.y,q.z},axis),q.w)/radians,360.f);
}
// Split palm roll over the forearm and wrist, retaining the original elbow and wrist positions.
template<class Track> void distributeRoll(Track& part,int model,int frames){
    const auto& rest=limbBind[model];
    const auto* parent=fabric_parents+fabric_starts[model];
    auto read=[&](int f,int k){
        Q q;
        std::memcpy(&q,part.at(f)+3+4*k,sizeof(q));
        return q;
    };
    auto write=[&](int f,int k,Q q){
        q=unit(q);
        std::memcpy(&part.data[size_t(f)*(3+4*part.count)+3+4*k],&q,sizeof(q));
    };
    for(int j:{10,14}){
        const int elbow=part.indices[j],wrist=part.indices[j+1];
        const auto axis=unit(part.bind[wrist]);
        struct Roll {Q bend,palm;float angle;};
        std::vector<Roll> samples(frames);
        for(int f=0;f<frames;++f){
            const auto lower=read(f,elbow);
            const auto hand=read(f,wrist);
            const auto twist=axialDegrees(inverse(rest[j])*lower,axis);
            const auto bend=unit(lower*axis_angle(axis,-twist));
            const auto palm=unit(inverse(bend)*lower*hand*inverse(rest[j+1]));
            samples[f]={bend,palm,axialDegrees(palm,axis)};
        }
        std::vector<Q> hands(frames);
        for(int f=0;f<frames;++f){
            const auto& pose=samples[f];
            float roll=0;
            // Keep a branch cut in an over-rotated source from flipping the sleeve between frames.
            for(int t=-5;t<=5;++t)
                roll+=std::clamp(samples[std::clamp(f+t,0,frames-1)].angle,-115.f,115.f)*(6-std::abs(t))/36.f;
            const float fore=std::clamp(.84f*roll,-94.f,94.f);
            const float residual=std::clamp(pose.angle-fore,-22.f,22.f);
            const auto swing=unit(axis_angle(axis,-pose.angle)*pose.palm);
            const float degrees=2*std::acos(std::min(1.f,std::abs(swing.w)))/radians;
            const auto flex=slerp(Q{},swing,std::min(1.f,82.f/std::max(.001f,degrees)));
            write(f,elbow,pose.bend*axis_angle(axis,fore));
            hands[f]=unit(axis_angle(axis,residual)*flex*rest[j+1]);
        }
        // Only filter spans surrounding a discontinuity, leaving steady contact untouched.
        for(int f=0;f<frames;++f){
            float gain=0;
            Q sum{0,0,0,0};
            for(int t=-4;t<=4;++t){
                const auto i=std::clamp(f+t,0,frames-1);
                const auto q=hands[i];
                const auto step=std::abs((inverse(hands[std::max(i-1,0)])*q).w);
                gain=std::max(gain,smooth_weight((.995f-step)*38.f)*(1.f-.05f*t*t));
                const float w=(5-std::abs(t))*((inverse(hands[f])*q).w<0?-1.f:1.f);
                sum.x+=q.x*w;sum.y+=q.y*w;sum.z+=q.z*w;sum.w+=q.w*w;
            }
            write(f,wrist,slerp(hands[f],unit(sum),gain));
        }
    }
    // Twist helpers carry skin weights but are not the chain driving hand/foot targets.
    const auto& rig=detail_rigs[model];
    for(int j:{9,10,13,14,16,20}){
        int owner=part.indices[j];
        const auto segment=part.bind[part.indices[j+1]];
        auto axis=unit(segment);
        std::vector<float> angles(frames);
        for(int f=0;f<frames;++f)
            angles[f]=axialDegrees(inverse(rest[j])*read(f,owner),axis);
        float fraction=0;
        for(int i=rig.start;i<rig.end;++i){
            const auto& detail=details[i];
            if(parent[detail.index]!=owner||std::string_view(detail.name).find("Twist")==std::string_view::npos)continue;
            const auto k=detail.index;
            const float share=owner==part.indices[j]?(j==10||j==14?-.72f:-.44f):
                std::min(-fraction,length(part.bind[k])/std::max(1.f,length(segment)));
            for(int f=0;f<frames;++f)
                write(f,k,axis_angle(axis,share*angles[f])*read(f,k));
            fraction+=share;
            axis=rotate(inverse(read(0,k)),axis);
            owner=k;
            if(fraction>=0)break;
        }
    }
}
}
