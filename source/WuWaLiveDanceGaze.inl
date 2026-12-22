    // Computed once on the background load path. Slots are Up, Down, Left, Right.
    std::vector<std::array<unsigned char,4>> gaze[2];
    int authored_gaze{};
    void prepare_gaze(){
        if(!has_faces_v2())return;
        static constexpr float forwardX[]={
#include "WuWaLiveEyeAxes.inl"
        };
        static_assert(std::size(forwardX)==std::size(detail_rigs));
        for(int side=0;side<sides();++side){
            const int id=side?reply:lead;
            auto& dst=gaze[side];
            auto value=[&](int f,int ch)->int{
                int slot=v2_slot[ch];
                return slot<0?0:faces_v2[(size_t(f)*2+side)*v2_ch_ids.size()+slot];
            };
            bool common=false,separate=false;
            for(int f=0;f<frames;++f){
                for(int c=18;c<=21;++c)common|=value(f,c)!=0;
                for(int c=116;c<=123;++c)separate|=value(f,c)!=0;
            }
            if(common||separate){
                authored_gaze|=1<<side;
                if(common||wuwa_live_preview::shapes[id][116].count)continue;
                // A common-only rig can show the midpoint of the two authored directions.
                dst.resize(frames);
                for(int f=0;f<frames;++f){
                    int x=(value(f,118)-value(f,120)+value(f,121)-value(f,119))/2;
                    int y=(value(f,122)-value(f,116)+value(f,123)-value(f,117))/2;
                    dst[f]={static_cast<unsigned char>(std::max(y,0)),static_cast<unsigned char>(std::max(-y,0)),
                            static_cast<unsigned char>(std::max(-x,0)),static_cast<unsigned char>(std::max(x,0))};
                }
                continue;
            }
            const auto& part=parts[side];
            const auto* parents=fabric_parents+fabric_starts[id];
            std::vector<Q> head(frames);
            for(int f=0;f<frames;++f){
                const auto* pose=part.at(f);
                Q q{};
                for(int j=detail_rigs[id].mapped[5];j>=0;j=parents[j]){
                    const auto* v=pose+3+4*j;
                    q=Q{v[0],v[1],v[2],v[3]}*q;
                }
                head[f]=unit(q);
            }
            // Look a little ahead of a turn. Measure relative to the skull,
            // so translations and a stationary tilted head do not generate gaze.
            const float x=forwardX[id];
            const V3 forward{x,-std::sqrt(1-x*x),0},right{0,0,-1},up=cross(forward,right);
            std::vector<V2> leadMotion(frames);
            for(int f=0;f<frames;++f){
                const auto future=rotate(inverse(head[f])*head[std::min(f+8,frames-1)],forward);
                const float amount=.42f*.022f/radians;
                float dx=dot(future,right)*amount,dy=dot(future,up)*amount;
                const float scale=std::max(1.f,std::hypot(dx,dy)/.24f);
                leadMotion[f]={dx/scale,dy/scale};
            }
            dst.resize(frames);
            for(int f=0;f<frames;++f){
                float dx=0,dy=0;
                for(int d=-4;d<=4;++d){
                    auto a=leadMotion[std::clamp(f+d,0,frames-1)];
                    const float w=(5-std::abs(d))/25.f;
                    dx+=w*a.x;dy+=w*a.y;
                }
                auto weight=[](float v){return static_cast<unsigned char>(std::max(v,0.f)*255+.5f);};
                dst[f]={weight(dy),weight(-dy),weight(-dx),weight(dx)};
            }
        }
    }
