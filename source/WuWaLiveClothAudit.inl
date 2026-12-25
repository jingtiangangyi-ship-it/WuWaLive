// Sample the incoming and submitted local transforms at the existing Fill boundary.
// No engine objects escape the callback. A busy sampler drops a sample, never a pose.
struct ClothAudit {
    std::mutex lock;
    uint64_t generation{},last{};
    int model{-1};
    const char* route="pending";
    float time{};
    struct Motion {
        double before{},after{},difference{};
        int count{};
        static double angle2(pose::Q a,pose::Q b){
            const float dot=a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;
            const double angle=2*std::acos(std::clamp(std::abs(dot)/std::sqrt(pose::norm2(a)*pose::norm2(b)),0.f,1.f))/pose::radians;
            return angle*angle;
        }
        void add(pose::Q in,pose::Q out,pose::Q prevIn,pose::Q prevOut){
            before+=angle2(in,prevIn);after+=angle2(out,prevOut);difference+=angle2(in,out);++count;
        }
    };
    Motion body{},skirt{},hair{},trim{};
    int samples{};
    std::array<pose::Q,512> raw{},written{};
    void observe(const char* applied,uint64_t session,uint64_t now,float t,int id,const CrossRig& rig,
                 const pose::Transform* input,const pose::Transform* output){
        if(!pose::fabric_supported(id)||rig.count>int(raw.size())||pose::detail_rigs[id].count!=rig.count)return;
        std::unique_lock guard(lock,std::try_to_lock);
        if(!guard)return;
        if(generation!=session||model!=id||route!=applied){
            route=applied;
            last=0;generation=session;model=id;body={};skirt={};hair={};trim={};samples=0;
        }
        if(now<last+100)return;
        const bool continuous=last&&now-last<=240&&t>=time&&t-time<.4f;
        auto sample=[&](int index,Motion& motion){
            if(index<0||index>=rig.count)return;
            auto a=input[index].rotation,b=output[index].rotation;
            if(continuous&&pose::norm2(a)>.5f&&pose::norm2(b)>.5f&&
               pose::norm2(raw[index])>.5f&&pose::norm2(written[index])>.5f)
                motion.add(a,b,raw[index],written[index]);
            raw[index]=a;written[index]=b;
        };
        for(int i:{2,16,17,20,21})sample(rig.index[i],body);
        const auto& range=pose::detail_rigs[id];
        for(int i=range.start;i<range.end;++i){
            const auto& d=pose::details[i];
            if(id==76 && d.group==1)sample(d.index,hair);
            if(id==76 && d.group==3)sample(d.index,trim);
            if(d.group==2&&std::string_view(d.name).find("Tail")==std::string_view::npos)sample(d.index,skirt);
        }
        last=now;time=t;
        if(continuous)++samples;
    }
    bool report(int side,char (&line)[512]){
        std::scoped_lock guard(lock);
        if(!samples)return false;
        auto rms=[](double sum,int count){return count?std::sqrt(sum/count):-1.;};
        sprintf_s(line,"DUET_FILL side=%d model=%d gen=%llu t=%.3f intervals=%d body_n=%d body_in_out_gap=%.3f,%.3f,%.3f skirt_n=%d skirt_in_out_gap=%.3f,%.3f,%.3f physics=%s",
            side,model,static_cast<unsigned long long>(generation),double(time),samples,
            body.count,rms(body.before,body.count),rms(body.after,body.count),rms(body.difference,body.count),
            skirt.count,rms(skirt.before,skirt.count),rms(skirt.after,skirt.count),rms(skirt.difference,skirt.count),route);
        if(model==76){
            const auto used=std::strlen(line);
            sprintf_s(line+used,sizeof(line)-used," hair_out_gap=%.3f,%.3f trim_out_gap=%.3f,%.3f",
                rms(hair.after,hair.count),rms(hair.difference,hair.count),
                rms(trim.after,trim.count),rms(trim.difference,trim.count));
        }
        body={};skirt={};hair={};trim={};samples=0;
        return true;
    }
};
