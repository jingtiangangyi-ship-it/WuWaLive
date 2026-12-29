// Place variable-length shots on the prepared audio and motion tracks.
inline cinematography::MmdSequence plan_mmd(const Ensemble& cast,
        const std::array<cinematography::Placement,max_cast>& stage){
    using namespace cinematography;
    using S=ShotMV;
    MmdSequence result;
    if(!cast.primaryClip||cast.count<1||cast.count>max_cast||cast.duration<=0)return result;
    const auto& music=cast.primaryClip->rhythm;
    result.period=music.period;
    const float beat=music.period>0?music.period:.5f;
    const int n=cast.count;
    for(int k=0;k<n;++k){
        const auto& m=cast.members[k];
        if(!m.clip||m.clip->motion[m.clipSide].empty())return {};
    }
    auto sampleMark=[&](int k,float t)->const Mark&{
        const auto& m=cast.members[k];
        const auto& v=m.clip->motion[m.clipSide];
        return v[std::clamp(int(t*6+.5f),0,int(v.size()-1))];
    };
    auto world=[&](int k,V3 point){
        const auto& m=cast.members[k];
        const auto& p=stage[m.ownStage?k:m.groupLead];
        const float a=p.yaw*radians;
        return V3{p.forward+point.x*std::cos(a)-point.y*std::sin(a),
                  p.side+point.x*std::sin(a)+point.y*std::cos(a),p.height+point.z};
    };
    // Local onset search keeps small tempo errors from accumulating over a song.
    auto snap=[&](float t,float radius){
        float best=0,chosen=t;
        const int center=int(t*Rhythm::hz),window=int(radius*Rhythm::hz);
        for(int j=(std::max)(0,center-window);j<=center+window&&j<int(music.attack.size());++j){
            const float x=j/float(Rhythm::hz);
            const float score=music.attack[j]-.65f*std::abs(x-t)/radius;
            if(score>best){best=score;chosen=x;}
        }
        return chosen;
    };
    std::array<float,max_cast> last{};
    last.fill(-10.f);
    auto motionAt=[&](float t){
        float activity=0;
        for(int k=0;k<n;++k){
            const auto& a=sampleMark(k,t);
            const auto& b=sampleMark(k,t-.17f);
            const float speed=length(a.left-b.left)+length(a.right-b.right)+
                length(a.head-b.head)*2+length(a.footL-b.footL)+length(a.footR-b.footR);
            activity=(std::max)(activity,std::clamp(speed/125.f,0.f,1.f));
        }
        return activity;
    };
    auto attack=[&](float t){
        float peak=0;
        for(int j=int(t*Rhythm::hz)-2;j<=int(t*Rhythm::hz)+2;++j)
            if(j>=0&&j<int(music.attack.size()))peak=(std::max)(peak,music.attack[j]);
        return peak;
    };
    const bool synced=music.period>0;
    float cursor=0,lastCut=-10,lastRear=-9,lastRise=-10,lastAccent=-5,lastFace=-6,lastHigh=-7;
    S previous=S::Hold;
    while(cursor<cast.duration){
        float movement=0;
        for(int j=0;j<8;++j)movement+=motionAt(cursor+j*.17f)/8;
        const float power=(music.at(cursor+.2f)+music.at(cursor+.75f)+music.at(cursor+1.4f))/3;
        const float drive=synced?.58f*power+.42f*movement:movement*.75f;
        const bool accent=synced&&drive>.61f&&attack(cursor)>.56f&&cursor-lastAccent>3.5f;
        const float ideal=accent?1.32f:std::lerp(4.8f,1.72f,drive);
        float end=cursor+ideal,bestBoundary=-10;
        // A beat is a candidate, not a mandatory edit. Prefer a movement landing or musical change.
        const float grid=synced?beat:1.f/6;
        for(int j=1;j*grid<ideal+1.25f;++j){
            const float t=synced?snap(cursor+j*grid,beat*.27f):cursor+j*grid;
            if(t-cursor<(accent?.85f:1.7f))continue;
            const float landing=motionAt(t-.17f)-motionAt(t+.17f);
            const float score=.65f*landing+.55f*attack(t)+std::abs(music.at(t+.4f)-music.at(t-.4f))
                -.75f*std::abs(t-cursor-ideal);
            if(score>bestBoundary){bestBoundary=score;end=t;}
        }
        if(cast.duration-end<1.4f)end=cast.duration;
        const bool ending=end==cast.duration;
        float direction=1,turnAmount=0,lift=0,reach=0,face=0,stepSpeed=0;
        S type=S::Full;
        int actor=0;
        float best=-1,spread=0,depth=0;
        bool left=false;
        const auto origin=world(0,sampleMark(0,cursor).hip);
        float closest=1e6f;
        bool handL=false;
        for(int k=0;k<n;++k){
            const auto& member=cast.members[k];
            const auto& clip=*member.clip;
            const auto& a=sampleMark(k,cursor);
            const auto offset=world(k,a.hip)-origin;
            spread=(std::max)(spread,std::abs(offset.y));
            depth=(std::max)(depth,std::abs(offset.x));
            float expression=0,legs=0,turn=0,armL=0,armR=0,mask=0;
            for(float t=cursor;t<(std::min)(end,cursor+1.25f);t+=1.f/12){
                const auto& p=sampleMark(k,t);
                const auto& q=sampleMark(k,t-.17f);
                legs=(std::max)(legs,length(p.footL-q.footL)+length(p.footR-q.footR));
                armL=(std::max)(armL,length(p.left-q.left)+.25f*length(p.left-p.hip));
                armR=(std::max)(armR,length(p.right-q.right)+.25f*length(p.right-p.hip));
                turn=(std::max)(turn,1-dot(p.across,q.across));
                if((std::min)(length(p.head-p.left),length(p.head-p.right))<31)mask=1;
                auto weight=[&](int id){
                    const int side=member.clipSide;
                    const unsigned word=clip.has_faces_v2()?clip.face_word_v2(t,45*side+id/4):clip.face_word(t,3*side+id/4);
                    return float((word>>(8*(id%4)))&255)/255;
                };
                expression=(std::max)({expression,weight(6)*.65f,std::abs(weight(7)-weight(8)),
                                        (weight(1)+weight(2)+weight(9)+weight(10))*.35f});
                if(n==2&&k==0){
                    const auto& partner=sampleMark(1,t);
                    for(bool useLeft:{false,true})for(auto other:{partner.left,partner.right}){
                        const float d=length(world(0,useLeft?p.left:p.right)-world(1,other));
                        if(d<closest){closest=d;handL=useLeft;}
                    }
                }
            }
            const float arm=(std::max)(armL,armR);
            const float score=.012f*(arm+legs)+expression+turn+.35f*mask+
                .35f*std::clamp((cursor-last[k])/beat,0.f,7.f)+.002f*offset.x;
            if(score>best){
                best=score;actor=k;left=armL>armR;
                const auto& finish=sampleMark(k,end);
                turnAmount=(std::max)(turn,1-dot(a.across,finish.across));
                lift=finish.head.z-a.head.z;reach=arm;face=expression+.3f*mask;stepSpeed=legs;
                const float delta=world(k,finish.hip).y-world(k,a.hip).y;
                direction=std::abs(delta)>10?(delta>0?1.f:-1.f):(left?-1.f:1.f);
            }
        }
        const bool spaced=cursor-lastCut>2.5f;
        if(ending)type=S::Hold;
        else if(cursor==0||((lift>14||stepSpeed>30)&&cursor-lastRise>20&&cursor-lastRear>8&&drive<.56f))type=S::Rise;
        else if(cursor-lastRear>21&&cursor-lastRise>8&&movement>.15f&&end-cursor>2&&drive<.61f&&(turnAmount>.38f||cursor-lastRear>32))type=S::Rear;
        else if(n==2&&closest<31&&previous!=S::Contact&&spaced&&cursor-lastCut>4)type=S::Contact;
        else if(accent)type=reach>52?S::Tilt:S::Punch;
        else if(previous==S::Punch||previous==S::Tilt)type=S::Reveal;
        else if(movement<.13f&&power<.32f)type=S::Hold;
        else if(n==2&&turnAmount>.45f&&spaced)type=S::Reverse;
        else if(cursor-lastFace>9&&drive<.56f&&(face>.48f||(movement<.38f&&cursor-lastFace>15)))type=S::Face;
        else if(cursor-lastHigh>14&&(stepSpeed>33||depth>70)&&drive>.32f)type=S::High;
        else if(turnAmount>.45f)type=S::Glide;
        else if(depth>spread*.55f&&depth>70&&previous!=S::High)type=S::High;
        else if(reach>42)type=S::Reach;
        else if(stepSpeed>28&&drive>.53f)type=S::Low;
        else type=drive>.52f?S::Waist:S::Glide;
        if(type==previous&&!ending){
            if(type==S::Glide||type==S::Reach)type=drive>.55f?S::Low:S::Waist;
            else type=S::Full;
        }
        if(type==S::Contact){actor=0;left=handL;}
        if(type==S::Face)lastFace=cursor;
        if(type==S::High)lastHigh=cursor;
        if(type==S::Rise)lastRise=cursor;
        if(type==S::Rear)lastRear=cursor;
        if(type==S::Punch||type==S::Tilt)lastAccent=cursor;
        const bool angleBreak=type==S::Rear||previous==S::Rear||type==S::Reverse||previous==S::Reverse;
        const bool cut=cursor==0||angleBreak||type==S::Rise||type==S::Contact||
            (accent&&cursor-lastCut>1.35f)||(spaced&&attack(cursor)>.64f&&drive>.56f&&!ending);
        if(cut)lastCut=cursor;
        if(type==S::Waist||type==S::Face||type==S::Reverse||type==S::Punch||
           type==S::Rise||type==S::Rear||type==S::Tilt)last[actor]=cursor;
        result.cues.push_back({cursor,end,direction,type,actor,left,cut,drive});
        previous=type;cursor=end;
    }
    return result;
}
