#pragma once
#include "WuWaLivePoseMath.hpp"
#include <vector>
#include <array>
#include <cmath>
#include <algorithm>
#include <cstdint>

namespace wuwa_live_dance::cinematography {
using namespace wuwa_live_pose;
enum Shot { Establish, Dolly, Crane, Portrait, Truck, Rising, Steps, Gesture,
            Duet, Shoulder, Hands, Formation, Tracking, Arc, Vertigo, Finale, Count };
inline constexpr const char* names[]={"establish","dolly","crane","portrait","truck","rise",
    "steps","gesture","duet","shoulder","hands","formation","track","arc","vertigo","finale"};
struct Cue {
    float start{},end{},direction{},strength{};
    Shot shot{};
    int actor{};
    bool cut{};
};
template<class Entry> struct Sequence {
    std::vector<Entry> cues;
    float period{};
    size_t index(float time) const {
        auto it=std::upper_bound(cues.begin(),cues.end(),time,[](float t,const Entry& s){return t<s.start;});
        return it==cues.begin()?0:size_t(it-cues.begin()-1);
    }
};
enum class ShotMV { Full, Waist, Face, Reach, Reveal, Punch, Tilt, Low, High, Hold, Contact, Reverse, Rise, Rear, Glide };
struct CutMV {
    float start{},end{},direction{};
    ShotMV shot{};
    int actor{};
    bool left{},cut{};
    float drive{};
};
using Plan=Sequence<Cue>;
using MmdSequence=Sequence<CutMV>;
struct Programs {Plan cinema;MmdSequence mv;};
struct Mark {
    V3 head{},hip{},left{},right{},footL{},footR{},across{};
};
struct Placement {float forward{},side{},height{},yaw{};};
struct Rhythm {
    static constexpr int hz=40;
    std::vector<float> attack,level;
    float period{};
    void scan(const char* pcm,size_t size,int rate){
        const int hop=rate/hz;
        if(!pcm||hop<1||size<size_t(rate)*4)return;
        const auto* data=reinterpret_cast<const int16_t*>(pcm);
        const int n=int(size/4/size_t(hop));
        attack.resize(n);level.resize(n);
        float bass=0,previous=0,lastBass=0,lastHigh=0;
        const int stride=(std::max)(1,rate/8000);
        for(int i=0;i<n;++i){
            float high=0,low=0,total=0;
            for(int j=0;j<hop;j+=stride){
                const size_t k=(size_t(i)*hop+j)*2;
                const float x=(float(data[k])+float(data[k+1]))/65536.f;
                bass+=.105f*(x-bass);
                low+=bass*bass;total+=x*x;high+=(x-previous)*(x-previous);previous=x;
            }
            low=std::sqrt(low);high=std::sqrt(high);
            level[i]=std::sqrt(total);
            attack[i]=(std::max)(0.f,low-lastBass)+.55f*(std::max)(0.f,high-lastHigh);
            lastBass=low;lastHigh=high;
        }
        auto raw=attack;
        auto volume=level;
        for(int i=0;i<n;++i){
            float sum=0,energy=0;
            int a=(std::max)(0,i-24),b=(std::min)(n,i+24);
            for(int j=a;j<b;++j){sum+=raw[j];energy+=volume[j];}
            attack[i]=std::clamp((raw[i]/(.01f+sum/(b-a))-1.f)*.25f,0.f,1.f);
            level[i]=energy/(b-a);
        }
        auto sorted=level;
        std::sort(sorted.begin(),sorted.end());
        const float floor=sorted[n/10],range=(std::max)(.04f,sorted[n*9/10]-floor);
        for(auto& x:level)x=std::clamp((x-floor)/range,0.f,1.f);
        float best=0;
        for(int lag=13;lag<=32;++lag){
            float score=0;
            for(int i=lag*2;i<n;++i)
                score+=attack[i]*(attack[i-lag]+.45f*attack[i-2*lag]+.2f*(attack[i-lag-1]+attack[i-lag+1]));
            if(score>best){best=score;period=lag/float(hz);}
        }
    }
    float at(float time)const{
        return level.empty()?.42f:level[std::clamp(int(time*hz),0,int(level.size()-1))];
    }
    float boundary(float start,float target,float& strength)const{
        float best=-10,chosen=target;
        const int center=int(target*hz);
        for(int i=(std::max)(center-43,int((start+2.75f)*hz));i<=center+43&&i<int(attack.size());++i){
            const float x=i/float(hz);
            const float score=attack[i]+.8f*std::abs(at(x+.4f)-at(x-.4f))-.56f*std::abs(target-x);
            if(score>best){best=score;chosen=x;strength=attack[i];}
        }
        return chosen;
    }
};
}

