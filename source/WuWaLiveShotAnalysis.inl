// Called on the existing album preparation worker. Evaluate only the ancestry
// of seven landmarks every ten animation frames, never the cloth hierarchy.
inline void Clip::scan_performance(){
    if(has_music)rhythm.scan(pcm.data(),pcm.size(),rate);
    for(int s=0;s<sides();++s){
        const auto& p=parts[s];
        const int id=s?reply:lead;
        if(id<0||id>=int(std::size(detail_rigs))||p.count!=detail_rigs[id].count||p.count<=0)continue;
        const auto* par=fabric_parents+fabric_starts[id];
        const auto& map=detail_rigs[id].mapped;
        std::vector<bool> use(p.count);
        for(int key:{0,5,7,9,11,13,16,20}){
            int j=map[key];
            if(j<0||j>=p.count)return;
            while(j>0&&!use[j]){use[j]=true;j=par[j];}
        }
        std::vector<int> chain;
        for(int j=1;j<p.count;++j)if(use[j])chain.push_back(j);
        std::vector<V3> pos(p.count);
        std::vector<Q> rot(p.count);
        auto& marks=motion[s];marks.reserve((frames+9)/10);
        const Q toStage=inverse(p.basis);
        for(int i=0;i<frames;i+=10){
            const float* d=p.at(i);
            pos[0]=rotate(toStage,p.bind[0]+V3{d[0],d[1],d[2]});
            rot[0]=unit(toStage*Q{d[3],d[4],d[5],d[6]});
            for(int j:chain){
                const auto* q=d+3+4*j;
                pos[j]=pos[par[j]]+rotate(rot[par[j]],p.bind[j]);
                rot[j]=unit(rot[par[j]]*Q{q[0],q[1],q[2],q[3]});
            }
            marks.push_back({pos[map[5]],pos[map[0]],pos[map[9]],pos[map[13]],pos[map[16]],pos[map[20]],
                             unit(pos[map[11]]-pos[map[7]])});
        }
    }
}

inline cinematography::Plan plan_performance(const Ensemble& cast,
        const std::array<cinematography::Placement,max_cast>& stage){
    using namespace cinematography;
    Plan plan;
    if(!cast.primaryClip||cast.count<1||cast.count>max_cast||cast.duration<=0)return plan;
    const auto& audio=cast.primaryClip->rhythm;
    plan.period=audio.period;
    const int n=cast.count;
    struct Basis {float x,y;V3 origin;};
    std::array<Basis,max_cast> basis{};
    for(int k=0;k<n;++k){
        const auto& m=cast.members[k];
        if(!m.clip||m.clip->motion[m.clipSide].empty())return {};
        const auto& p=stage[m.ownStage?k:m.groupLead];
        basis[k]={std::cos(p.yaw*radians),std::sin(p.yaw*radians),{p.forward,p.side,p.height}};
    }
    auto world=[&](int k,V3 p){
        const auto& b=basis[k];
        return b.origin+V3{p.x*b.x-p.y*b.y,p.x*b.y+p.y*b.x,p.z};
    };
    auto mark=[&](int k,int frame)->const Mark&{
        const auto& m=cast.members[k];
        const auto& v=m.clip->motion[m.clipSide];
        return v[std::clamp(frame,0,int(v.size()-1))];
    };
    std::array<int,Count> lastUse{};
    lastUse.fill(-20);
    float strength=0;
    for(float start=0;start<cast.duration;){
        Cue cue{};cue.start=start;cue.strength=strength;
        const float power=audio.at(start+1.1f);
        const float beat=audio.period>0?audio.period:.5f;
        const float target=start+std::clamp(beat*(power>.68f?8.f:power>.3f?10.f:13.f),3.35f,7.3f);
        strength=0;
        cue.end=audio.boundary(start,target,strength);
        if(cast.duration-cue.end<2.7f)cue.end=cast.duration;
        const int first=int(start*6),last=(std::max)(first+1,int(cue.end*6));
        float hand=0,foot=0,spin=0,travel=0,low=0,jump=0,contact=0,face=0,depth=0,spread=0,change=0;
        float best=-1,sideMotion=0,disagreement=0,referenceSpeed=0;
        for(int k=0;k<n;++k){
            float speed=0,legs=0,turn=0;
            const auto& initial=mark(k,first);
            for(int j=first+1;j<=last;++j){
                const auto& now=mark(k,j);const auto& prev=mark(k,j-1);
                const V3 delta=now.hip-prev.hip;
                if(k>0&&n>2){
                    const auto& ref=mark(0,j);const auto& past=mark(0,j-1);
                    const V3 refDelta=ref.hip-past.hip;
                    const V3 l=ref.left-past.left-refDelta,r=ref.right-past.right-refDelta;
                    referenceSpeed+=length(l)+length(r);
                    disagreement+=length(now.left-prev.left-delta-l)+length(now.right-prev.right-delta-r);
                }
                speed+=length(now.left-prev.left-delta)+length(now.right-prev.right-delta);
                legs+=length(now.footL-prev.footL)+length(now.footR-prev.footR);
                turn+=length(now.across-prev.across);
                const float support=(std::min)(now.footL.z,now.footR.z);
                jump=(std::max)(jump,support-12);
                low=(std::max)(low,1.f-(now.head.z-support)/145.f);
                if(k==0&&n==2){
                    const auto& other=mark(1,j);
                    float nearest=1e5f;
                    for(auto l:{now.left,now.right})for(auto r:{other.left,other.right})
                        nearest=(std::min)(nearest,length(world(0,l)-world(1,r)));
                    if(nearest<28)contact+=1.f/(last-first);
                    const auto a=world(0,now.across)-basis[0].origin;
                    const auto b=world(1,other.across)-basis[1].origin;
                    if(dot(a,b)<-.25f&&length(world(0,now.head)-world(1,other.head))<160)
                        face+=1.f/(last-first);
                }
            }
            const float inv=1.f/(last-first);
            speed*=inv;legs*=inv;turn*=inv;
            const V3 path=mark(k,last).hip-initial.hip;
            const float activity=speed+legs*.55f+turn*30;
            if(activity>best){best=activity;cue.actor=k;sideMotion=path.y;}
            hand=(std::max)(hand,speed);foot=(std::max)(foot,legs);
            spin=(std::max)(spin,turn);travel=(std::max)(travel,length(path));
            for(int q=0;q<k;++q){
                const V3 gap=world(k,initial.hip)-world(q,mark(q,first).hip);
                const V3 endGap=world(k,mark(k,last).hip)-world(q,mark(q,last).hip);
                depth=(std::max)(depth,std::abs(gap.x));
                spread=(std::max)(spread,std::abs(gap.y));
                change=(std::max)(change,length(endGap-gap));
            }
        }
        const int index=int(plan.cues.size());
        cue.direction=std::abs(sideMotion)>25?(sideMotion>0?-1.f:1.f):(index%2?1.f:-1.f);
        float high=-100;
        auto propose=[&](Shot type,float score){
            const int age=index-lastUse[type];
            score-=age<=1?10.f:age==2?2.3f:age<=4?.9f:age<=6?.4f:0.f;
            if(score>high){cue.shot=type;high=score;}
        };
        const bool airborne=jump>18;
        const bool synchronizedGroup=n>2&&disagreement<.28f*(referenceSpeed+1.f);
        const bool wide=airborne||spin>.49f||change>115||synchronizedGroup;
        propose(Dolly,1.2f+.7f*(1-power));
        propose(Arc,1.1f+(std::min)(1.6f,spin*3.f));
        propose(Crane,1.2f+power+(airborne?.9f:0.f));
        propose(Tracking,1.f+(std::min)(1.8f,travel/65));
        propose(Truck,1.05f+(std::min)(1.5f,spread/160));
        propose(Rising,1.f+low*3.8f);
        if(synchronizedGroup&&cue.strength>.7f&&index-lastUse[Vertigo]>7)propose(Vertigo,2.35f+power);
        if(n>1)propose(Formation,1.3f+(std::min)(1.8f,(change+depth)/105));
        if(!wide){
            if(n==2){
                propose(Duet,1.6f+face*1.5f);
                if(face>.22f)propose(Shoulder,1.55f+face*1.65f);
                if(contact>.14f)propose(Hands,2.f+contact*2.2f);
            }else{
                propose(Portrait,2.55f-1.25f*power-spin-(std::min)(1.f,travel/100));
                propose(Gesture,1.f+(std::min)(1.8f,hand/18));
                if(n==1&&foot>12)propose(Steps,1.25f+(std::min)(1.4f,foot/23));
                if(cue.strength>.68f&&index-lastUse[Vertigo]>7)propose(Vertigo,2.1f+power);
            }
        }
        if(n==2&&(cue.shot==Hands||cue.shot==Shoulder||cue.shot==Duet)){
            // Choose a side once for this entire shot, even when dancers cross.
            const int center=(first+last)/2;
            const V3 line=world(1,mark(1,center).hip)-world(0,mark(0,center).hip);
            const float depthAxis=line.x*basis[0].x+line.y*basis[0].y;
            const float lateral=line.x*basis[0].y-line.y*basis[0].x;
            cue.direction=depthAxis*lateral>0?-1.f:1.f;
            if(cue.shot==Shoulder){
                cue.direction=-cue.direction;
                cue.actor=depthAxis+cue.direction*lateral>0?0:1;
            }
        }
        if(!index)cue.shot=Establish;
        else if(cue.end==cast.duration)cue.shot=Finale;
        cue.cut=index>0&&cue.strength>.72f&&power>.55f&&!wide&&!plan.cues.back().cut&&cue.shot!=Finale;
        lastUse[cue.shot]=index;
        plan.cues.push_back(cue);
        start=cue.end;
    }
    return plan;
}
