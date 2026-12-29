// Evaluate both ends in the same current stage space. Blend focal length,
// framing and azimuth separately so a travelling camera cannot cut through a dancer.
const auto& cues=plan->cues;
const size_t index=plan->index(musicTimeSec);
const auto& cue=cues[index];
const bool seek=lastPlanTime_<0||musicTimeSec<lastPlanTime_-.08f||musicTimeSec>lastPlanTime_+.24f;
const bool changed=seek||lastCue_!=index||outCut;
if(changed){
    if(seek||cue.cut||outCut){
        camSpring_.reset();focusSpring_.reset();hasSmoothDist_=false;
        filmFocus_=0;outCut=true;
    }
    priorBias_=planBias_;planBias_=0;lastCue_=index;
}
lastPlanTime_=musicTimeSec;
struct Framing {V3 target{};float az{},el{3},fov{47},distance{},slide{};};
auto compose=[&](const cinematography::Cue& shot,float u){
    using namespace cinematography;
    Framing f;
    const float s=shot.direction;
    const int subject=std::clamp(shot.actor,0,n-1);
    const auto& person=actors[subject];
    const float progress=smoothstep01(u),v=2*progress-1;
    float margin=n>2?.75f:.81f,scale=1;
    switch(shot.shot){
        case Establish:f.el=19-14*progress;scale=1.42f-.42f*progress;f.slide=-s*38*(1-progress);break;
        case Dolly:f.fov=40;f.az=9*s;scale=1.17f-.22f*progress;break;
        case Crane:f.el=31-28*progress;f.az=s*(22-15*progress);scale=1.12f-.12f*progress;break;
        case Truck:f.slide=s*95*v;f.az=-12*s;f.fov=52;break;
        case Arc:f.az=s*(34*v);f.el=7.f-4.f*v;break;
        case Formation:f.el=18+13*progress;f.az=s*(8+18*progress);f.fov=55;margin=.71f;break;
        case Tracking:f.az=48*s;f.el=2;f.fov=42;f.slide=-s*34*v;break;
        case Rising:f.el=-8+15*progress;f.az=s*14;scale=1.12f-.15f*progress;break;
        case Finale:f.el=4+18*progress;f.az=s*23*progress;scale=1+progress*.58f;break;
        case Vertigo:f.fov=35+23*progress;f.el=1;break;
        case Duet:case Hands:case Shoulder:{
            f.az=s*(26.f+6.f*v);
            f.fov=40;f.el=5;
            if(shot.shot==Shoulder){
                f.az=s*(42.f+5.f*v);f.el=9;
                f.slide=s*18*v;
            }
            break;
        }
        case Portrait:case Gesture:case Steps:{
            f.az=shot.shot==Portrait?s*16:s*22;
            f.fov=shot.shot==Portrait?32.f:40.f;
            f.el=shot.shot==Steps?0.f:3.f;
            if(changed && &shot==&cue)
                planBias_=find_clear_az_bias(actors,n,subject,stFront,scrRight,f.az,220.f);
            f.az+=(&shot==&cue?planBias_:priorBias_);
            break;
        }
        default:break;
    }
    const float rad=f.az*radians;
    const V3 axis=unit(stFront*std::cos(rad)+scrRight*std::sin(rad));
    f.distance=solve_subset_framing(allIds,n,axis,f.fov,margin,f.target)*scale;
    const float vertical=std::tan(.5f*f.fov*radians)/asp;
    if(shot.shot==Portrait||shot.shot==Gesture||shot.shot==Steps){
        const float h=stableHeight_[subject];
        if(shot.shot==Portrait){
            f.target=person.head*.76f+person.chest*.24f;
            f.distance=h*(.27f-.04f*progress)/vertical;
            f.target=f.target+scrRight*(dot(person.liveFront,scrRight)*4.f);
        }else if(shot.shot==Steps){
            // Begin at the footwork then rise to a full figure before the next beat.
            const float lift=smoothstep01(std::clamp((progress-.24f)/.76f,0.f,1.f));
            V3 lower=person.pelvis;lower.z=person.feetZ+h*.21f;
            f.target=lower+(f.target-lower)*lift;
            f.distance=std::lerp(h*.27f/vertical,f.distance,lift);
        }else{
            const auto hands=(person.leftHand+person.rightHand)*.5f;
            f.target=person.chest*.52f+person.head*.29f+hands*.19f;
            f.distance=(std::max)(h*.38f/vertical,(length(person.rightHand-person.leftHand)*.55f+20)/std::tan(f.fov*radians*.5f));
            f.slide=17*s*v;
        }
    }else if(n==2&&(shot.shot==Duet||shot.shot==Shoulder||shot.shot==Hands)){
        const auto& a=actors[0];const auto& b=actors[1];
        const V3 center=(a.chest+b.chest)*.32f+(a.head+b.head)*.18f;
        const float gap=length(b.head-a.head);
        const float halfH=std::abs(b.head.z-a.head.z)*.5f+54.f;
        f.target=center;
        f.distance=(std::max)(halfH/vertical,(gap*.5f+39)/std::tan(.5f*f.fov*radians))+.35f*gap;
        if(shot.shot==Hands){
            float nearest=1e5f,totalWeight=0;V3 join{};
            for(auto l:{a.leftHand,a.rightHand})for(auto r:{b.leftHand,b.rightHand}){
                const float sep=length(r-l);
                nearest=(std::min)(nearest,sep);
                const float w=1.f/(1.f+sep*sep*.0025f);
                totalWeight+=w*w;join=join+(l+r)*(.5f*w*w);
            }
            join=join*(1.f/totalWeight);
            const float hold=smoothstep01(std::clamp((66-nearest)/41.f,0.f,1.f))*(1-smoothstep01(progress));
            f.target=center+(join-center)*hold;
            f.distance=std::lerp(f.distance,42.f/vertical,hold);
        }else if(shot.shot==Shoulder){
            const int farActor=subject;
            const float bias=.48f+.12f*progress;
            f.target=center+(actors[farActor].head-center)*bias;
            f.distance*=.92f;
        }
    }
    return f;
};
const float elapsed=(std::max)(0.f,musicTimeSec-cue.start);
const float span=(std::max)(.01f,cue.end-cue.start);
const auto current=compose(cue,std::clamp(elapsed/span,0.f,1.f));
Framing result=current;
if(index&&!cue.cut&&elapsed<span*.45f){
    const auto previous=compose(cues[index-1],1.f);
    const float duration=(std::min)(span*.45f,.64f+std::abs(previous.az-current.az)*.012f+
        std::abs(previous.distance-current.distance)*.0013f);
    const float u=smoothstep01(std::clamp(elapsed/duration,0.f,1.f));
    result.target=previous.target+(current.target-previous.target)*u;
    result.distance=std::lerp(previous.distance,current.distance,u);
    result.fov=std::lerp(previous.fov,current.fov,u);
    result.az=std::lerp(previous.az,current.az,u);
    result.el=std::lerp(previous.el,current.el,u);
    result.slide=std::lerp(previous.slide,current.slide,u);
    if(opticsDofEnabled.load()&&std::abs(previous.distance-current.distance)>150)
        stageDefocus.store(.085f*4*u*(1-u));
}
desiredFocus=result.target;azDeg=result.az;elevDeg=result.el;
rawDist=result.distance;baseHfov=result.fov;railOffset=result.slide;
if(!paused&&cue.shot==cinematography::Establish)stageCutFade.store(std::clamp(1.f-elapsed/.5f,0.f,1.f));
