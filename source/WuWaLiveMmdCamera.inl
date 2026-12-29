using S=cinematography::ShotMV;
const auto index=mv->index(musicTimeSec);
const auto& cue=mv->cues[index];
const bool seek=outCut||lastPlanTime_<0||musicTimeSec<lastPlanTime_-.08f||musicTimeSec>lastPlanTime_+.24f;
const bool changed=seek||index!=lastCue_;
if(changed){
    mvBlend_=!seek&&!cue.cut&&index==lastCue_+1;
    if(mvBlend_)mvFrom_=mvLast_;
    else{
        camSpring_.reset();focusSpring_.reset();hasSmoothDist_=false;
        filmFocus_=0;outCut=true;
    }
    lastCue_=index;planBias_=0;
}
lastPlanTime_=musicTimeSec;
const float elapsed=(std::max)(0.f,musicTimeSec-cue.start);
const float u=smoothstep01(std::clamp(elapsed/(cue.end-cue.start),0.f,1.f));
const float hit=smoothstep01(std::clamp(elapsed/.21f,0.f,1.f));
const float wave=4*u*(1-u);
const float lean=stageDutchRoll.load()?1.f:0.f;
const float side=cue.direction;
focusActor=std::clamp(cue.actor,0,n-1);
const auto& person=actors[focusActor];
const float height=stableHeight_[focusActor];
float crop=0,scale=1,zoomHit=0;
desiredFocus=person.chest;
switch(cue.shot){
    case S::Full:baseHfov=56-9*u;scale=1.13f-.13f*u;elevDeg=12-10*u;break;
    case S::Hold:baseHfov=44;elevDeg=2;break;
    case S::Rise:{
        // Travel from the feet to the face, easing into both ends.
        const float rise=smoothstep01(std::clamp((u-.05f)/.84f,0.f,1.f));
        V3 lower=person.pelvis;lower.z=person.feetZ+.19f*height;
        desiredFocus=lower*(1-rise)+(person.head*.72f+person.chest*.28f)*rise;
        crop=.30f+.1f*wave-.045f*rise;azDeg=side*(24-22*u);
        baseHfov=57-23*rise;elevDeg=-3+7*u;rollDeg=side*5*wave;
        break;
    }
    case S::Rear:{
        if(changed){
            const V3 back=person.liveFront*-1.f;
            planBias_=std::atan2(dot(back,scrRight),dot(back,stFront))/radians;
        }
        azDeg=planBias_+side*(14+54*u);elevDeg=9-8*u;
        desiredFocus=person.chest*.47f+person.head*.53f;
        crop=.28f+.16f*u;baseHfov=34+16*u;rollDeg=-side*6*wave;
        break;
    }
    case S::Glide:
        baseHfov=40+20*u;azDeg=side*(32-58*u);elevDeg=5+8*wave;
        rollDeg=side*(4+4*cue.drive)*wave;scale=1.06f;break;
    case S::Reach:{
        const auto hand=cue.left?person.leftHand:person.rightHand;
        const float arm=std::clamp(length(hand-person.chest)/76.f,0.f,1.f)*(1-u);
        const auto portrait=person.head*.63f+person.chest*.37f;
        desiredFocus=portrait+(hand-portrait)*(.48f*arm);
        crop=.29f+.22f*arm;baseHfov=58-22*u;
        azDeg=side*(27-19*u);rollDeg=side*8*wave;elevDeg=2+6*u;
        break;
    }
    case S::High:baseHfov=63-13*u;azDeg=side*(42-26*u);rollDeg=-side*5*wave;elevDeg=31-9*u;scale=1.12f;break;
    case S::Low:baseHfov=66-14*u;azDeg=side*(26-20*u);elevDeg=-9+12*u;rollDeg=side*7*wave;break;
    case S::Reveal:baseHfov=43+16*u;scale=.84f+.28f*u;rollDeg=side*6*(1-u);break;
    case S::Tilt:case S::Waist:case S::Punch:
        crop=.38f;desiredFocus=person.chest*.7f+person.head*.3f;
        azDeg=side*(cue.shot==S::Punch?6.f:27.f);baseHfov=49-10*u;rollDeg=side*5*wave;
        if(cue.shot==S::Tilt)rollDeg=side*(11-10*u);
        if(cue.shot==S::Punch)zoomHit=10;
        break;
    case S::Face:case S::Reverse:
        crop=.235f;desiredFocus=person.head*.81f+person.chest*.19f;
        azDeg=side*(17-15*u);baseHfov=39-8*u;crop-=.035f*u;
        if(cue.shot==S::Reverse&&n==2){
            const V3 gap=actors[1-focusActor].chest-person.chest;
            if(changed)planBias_=std::atan2(dot(gap,scrRight),dot(gap,stFront))/radians;
            azDeg=planBias_+side*26;crop=.32f;elevDeg=8;
        }
        break;
    case S::Contact:{
        const auto hand=cue.left?person.leftHand:person.rightHand;
        const auto pair=n==2?(actors[0].chest+actors[1].chest)*.5f:person.chest;
        desiredFocus=hand+ (pair-hand)*(.25f+.75f*u);
        crop=.30f+.32f*u;baseHfov=38+19*u;
        azDeg=side*(24-20*u);rollDeg=-side*6*wave;break;
    }
}
rollDeg*=lean;
if(crop>0){
    isSoloShot=true;
    if(cue.shot!=S::Reverse&&cue.shot!=S::Rear){
        if(changed)planBias_=find_clear_az_bias(actors,n,focusActor,stFront,scrRight,azDeg,195);
        azDeg+=planBias_;
    }
    rawDist=height*crop*asp/std::tan(.5f*baseHfov*radians);
}else{
    const V3 axis=stFront*std::cos(azDeg*radians)+scrRight*std::sin(azDeg*radians);
    rawDist=scale*solve_subset_framing(allIds,n,axis,baseHfov,.78f,desiredFocus);
}
// Optical accents land quickly without making the camera travel through the cast.
baseHfov+=zoomHit*(1-hit);
if(mvBlend_){
    const float duration=(std::min)((cue.end-cue.start)*.6f,1.65f-.72f*cue.drive);
    const float blend=smoothstep01(std::clamp(elapsed/duration,0.f,1.f));
    desiredFocus=mvFrom_.focus+(desiredFocus-mvFrom_.focus)*blend;
    azDeg=std::lerp(mvFrom_.az,azDeg,blend);
    elevDeg=std::lerp(mvFrom_.el,elevDeg,blend);
    rollDeg=std::lerp(mvFrom_.roll,rollDeg,blend);
    baseHfov=std::lerp(mvFrom_.fov,baseHfov,blend);
    rawDist=std::lerp(mvFrom_.dist,rawDist,blend);
}
mvLast_={desiredFocus,azDeg,elevDeg,rollDeg,baseHfov,rawDist};
