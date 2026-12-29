// All points are centimetres relative to the lead's mesh origin until published.
namespace choreography {
using namespace pose;
using handhold::World;
using handhold::ease;
using namespace wuwa_live_duo;
#include "WuWaLiveMocap.hpp"
struct Grip {
    V3 direction,normal;
    float reach{},press{},freeHand{};
};
struct Frame : carry::Frame {
    uint64_t stageSample{};
    int kind{};
    World world[2]{};
    Grip grip[2][2]{};
    float weight{},clasp{};
    captured::Pose motion[2]{};
};
inline float spacing(const CrossRigs& p,const World& a,const World& b,int kind){
    const float u=handhold::arm(p.source,1)*a.scale.x,v=handhold::arm(p.target,0)*b.scale.x;
    switch(kind){
    case Piggyback:return .39f*(u+v);
    case BackHug:return .31f*(u+v);
    case HeadPat:return .81f*u;
    case PartnerLift:return .34f*(u+v);
    case DanceDip:return .40f*(u+v);
    case Shake:return (u+v)*196.8f/117.f;
    case Talk:return (u+v)*144.f/117.f;
    case HighFive:return .69f*(u+v);
    default:return 0;
    }
}

inline V3 seated_thigh(V3 front,V3 out,V3 up){
    return unit(front*.85f+out*.37f-up*.055f);
}

inline bool plan(const CrossRigs& p,const World& a,const World& b,Frame& f){
    const auto up=axes[2],right=rotate(a.rotation,handhold::lateral(p.source)),front=pose::cross(right,up);
    const V3 shift{float(b.x-a.x),float(b.y-a.y),float(b.z-a.z)};
    const int k=f.kind;
    const bool behind=k==Piggyback;
    const float facingSign=facing(k)?-1.f:1.f;
    const auto gap=spacing(p,a,b,k);
    if(std::abs(dot(shift,front)-(behind?-gap:gap))>4||std::abs(dot(shift,right))>4||
       std::abs(right.z)>.05f||dot(right,rotate(b.rotation,handhold::lateral(p.target)))*facingSign<.985f)return false;
    const float span=handhold::arm(p.source,1)*a.scale.x,other=handhold::arm(p.target,0)*b.scale.x;
    const float small=(std::min)(span,other);
    if(!(small>1&&std::abs(shift.z)<.18f*small))return false;
    const auto shoulder=[](const CrossRig& r){return (r.reference[9].position.z+r.reference[13].position.z)*.5f;};
    const float high=shoulder(p.source)*a.scale.x,low=shoulder(p.target)*b.scale.x+shift.z;
    const float diff=high-low;
    if(k==Shake||k==Talk){
        if(k==Shake&&std::abs(diff)>1.42f*small)return false;
        f.weight=ease(f.time,0,.35f)*(1-ease(f.release,0,k==Shake?.96f:1.08f));
        return captured::plan(p,f.world,k,f.time,shift,front,(span+other)/117.f,f.motion,f.clasp);
    }
    if(behind&&(other<.75f*span||other>1.24f*span))return false;
    if(k==BackHug&&(diff<-.48f*small||diff>.53f*small))return false;
    if(k>=HighFive&&std::abs(diff)>.82f*small)return false;
    const bool stunt=k==PartnerLift||k==DanceDip;
    const float t=f.time,r=f.release;
    const float end=behind?3.15f:k==BackHug?1.91f:k==HeadPat?1.86f:k==PartnerLift?2.9f:k==DanceDip?2.74f:.84f;
    const float release=ease(r,0,end);
    const float duration=behind?3.45f:k==PartnerLift?2.96f:2.83f;
    const float phase=(behind||stunt)?(std::min)(t,duration)*(1-release):t;
    f.phase=phase;
    const float ready=ease(phase,.04f,k==HighFive?.78f:1.16f);
    f.weight=ready*((behind||stunt)?1.f:1-ease(r,.22f*end,end));
    const float dip=ease(phase,.2f,1.46f),rise=ease(phase,1.58f,3.24f);
    const float settle=ease(phase,1.1f,2.5f)*(1-release);
    const float breathe=std::sin(t*1.74f);
    f.fold=ease(phase,1.38f,2.48f);
    const float bow=ease(t,.34f,1.42f)*(1-ease(r,1.18f,1.84f));
    const float accept=ease(t,.22f,1.1f)*(1-ease(r,1.22f,1.78f));
    const float stroke=std::fmod((std::max)(0.f,t-2.04f),8.f);
    const float nod=ease(stroke,0,.97f)-ease(stroke,1.02f,1.88f)+ease(stroke,2.06f,3.22f)
        -ease(stroke,3.35f,4.6f)+.67f*(ease(stroke,5.51f,6.43f)-ease(stroke,6.56f,7.88f));
    const float brace=ease(phase,.22f,1.23f);
    const float lift=ease(phase,1.16f,2.53f);
    const float arc=ease(phase,1.03f,2.72f);
    const float catchWeight=ease(phase,2.18f,2.55f)-ease(phase,2.55f,2.94f);
    const float balance=std::sin(t*1.32f)*ease(phase,2.35f,2.94f);
    const float shiftWeight=(ease(phase,1.7f,2.47f)-ease(phase,2.53f,3.23f));
    if(k==PartnerLift)f.fold=ease(phase,1.34f,2.36f);
    if(k==DanceDip)f.fold=arc;
    const auto support=up*(p.source.reference[2].position.z*a.scale.x+span*(-.39f*dip+.29f*rise+.012f*breathe*rise))
        -front*(span*(.21f*dip-.12f*rise))+right*(small*(.042f*shiftWeight+.012f*breathe*rise));
    V3 origin[2];
    for(int i=0;i<2;++i){
        const auto& rig=i?p.target:p.source;
        const auto& w=i?b:a;
        const auto s=w.scale;
        if(!(s.x>.01f&&std::abs(s.x-s.y)<.01f&&std::abs(s.x-s.z)<.01f))return false;
        const auto side=handhold::lateral(rig),forward=pose::cross(side,up);
        const float sign=i?-1.f:1.f;
        const float arm=i?other:span;
        auto& body=f.parts[i];
        V3 hip=(i?shift:V3{})+up*(rig.reference[2].position.z*s.x);
        float pitch=0,yaw=0,roll=0,look=0,tilt=0;
        if(behind){
            const float mount=ease(phase,.66f,2.34f);
            if(i){
                auto seat=support-front*(.46f*span)+up*(.51f*span);
                hip=hip+(seat-hip)*mount-up*(.145f*other*dip*(1-f.fold));
                pitch=30*mount+1.15f*breathe*rise+3.6f*shiftWeight;
                // Let the passenger settle onto the support before the carrier stands.
                hip=hip-up*(.042f*small*shiftWeight);
                roll=-12*mount;look=19*mount;tilt=11*mount;
            }else{
                hip=support;
                pitch=36*dip-11*rise+1.05f*breathe*rise+3.1f*shiftWeight;
                look=-22*dip;tilt=16*dip-10*rise;
            }
        }else if(k==BackHug){
            const float close=ease(t,.29f,1.92f)*(1-release);
            const float reply=ease(t,1.22f,2.76f)*(1-ease(r,0,1.12f));
            const float lean=i?reply:close;
            const float turn=ease(t,i?.88f:.24f,i?2.15f:1.42f)*(1-ease(r,.25f,1.65f));
            const float squeeze=ease(t,2.34f+.27f*i,3.17f+.27f*i)-ease(t,3.26f+.27f*i,4.25f+.27f*i);
            pitch=(i?-2.f:6.f)*lean+(.81f*breathe+(i?-1.2f:1.4f)*squeeze)*settle;
            roll=(i?3.f:-9.f)*lean+.65f*breathe*settle;
            yaw=(i?8.f:-5.f)*lean;
            look=(i?29.f:-20.f)*turn+(i?-4.f:3.f)*reply;
            tilt=(i?-4.f:std::clamp(8.f+diff*.5f,3.f,20.f))*lean;
            const float crouch=i?0.f:std::clamp(diff*.35f,0.f,.18f*span)*close;
            hip=hip-up*(arm*.036f+crouch)+front*(span*(i?-.055f:.088f)*lean)
                +right*(small*(i?-.041f:.115f)*lean);
        }else if(k==HeadPat){
            // Answer with the neck first, then lean in under the hand.
            pitch=(i?10.f+1.6f*nod:5.f+1.2f*nod)*bow;
            tilt=i?(20+3.5f*nod)*accept:std::clamp(diff*.55f-2.f*nod,-7.f,16.f)*bow;
            roll=(i?3.f+2.f*nod:-2.f+.8f*nod)*bow;
            yaw=(i?3.f:-10.f+3.f*nod)*bow;
            look=(i?7.f+4.f*nod:4.f)*accept;
            const float extra=3.1f*ease(p.crown*b.scale.x/span,.74f,.90f);
            const float lower=i?std::clamp(10.f-diff+.62f*(p.crown*b.scale.x-16.f)+extra,0.f,.49f*other+extra):
                std::clamp(diff-24.f,0.f,.22f*span);
            hip=hip-up*(arm*.035f+lower*bow)+front*((i?-.019f:.047f)*arm*bow)
                +right*(arm*(i?.023f:.042f)*bow);
        }else if(k==PartnerLift){
            const float crouch=brace-lift;
            if(i){
                const float gain=std::clamp(.96f*span+.55f*diff,.62f*span,1.17f*span);
                hip=hip+up*(gain*lift-.16f*arm*crouch+.045f*small*catchWeight+.014f*small*balance)
                    -front*(.094f*small*lift);
                pitch=8*crouch-9*lift;tilt=21*lift;look=8*balance;
                roll=3*balance;
            }else{
                hip=hip-up*(.32f*arm*crouch+.064f*arm*lift-.025f*small*catchWeight)
                    -front*(.11f*arm*crouch)+right*(.018f*small*balance);
                pitch=18*crouch-6*lift;tilt=-26*lift+9*crouch;
            }
        }else if(k==DanceDip){
            const float turn=ease(phase,.32f,1.61f);
            if(i){
                hip=hip-front*(.22f*small*arc)+right*(.19f*small*arc)-up*((.34f*arm-.24f*diff)*arc);
                pitch=-53*arc;roll=17*arc;yaw=24*turn;
                tilt=-64*arc;look=-14*turn;
            }else{
                hip=hip+front*(.19f*small*arc)+right*(.095f*small*arc)-up*((.23f*arm+.22f*diff)*arc);
                pitch=29*arc;roll=-9*arc;yaw=16*turn;
                tilt=31*arc;look=9*turn;
            }
        }else{
            const auto pop=ease(t,.69f,1.03f)*(1-ease(t,1.04f,1.41f));
            const auto windup=ease(t,.08f+.10f*i,.48f)-ease(t,.50f,.96f);
            pitch=4+5*pop-7*windup;
            roll=sign*(2*pop-4*windup);
            yaw=sign*(9*windup-11*pop);
            tilt=std::clamp(sign*diff*.48f,-14.f,14.f);
            hip=hip-up*(arm*(.055f-.029f*pop));
        }
        origin[i]=hip;
        body.hip=rotate(inverse(w.rotation),hip-(i?shift:V3{}))*(1/s.x);
        body.torso=axis_angle(up,yaw)*axis_angle(forward,roll)*axis_angle(side,pitch);
        body.head=axis_angle(up,look)*axis_angle(forward,roll*.74f)*axis_angle(side,tilt);
    }
    const auto point=[&](int i,int bone){
        const auto& w=i?b:a;
        const auto& rig=i?p.target:p.source;
        return origin[i]+rotate(w.rotation*f.parts[i].torso,rig.reference[bone].position-rig.reference[2].position)*w.scale.x;
    };
    const auto set=[&](int i,int h,V3 center,V3 along,V3 normal,float reach,float press){
        const auto& w=i?b:a;
        const auto inv=inverse(w.rotation);
        f.parts[i].contact[h]=rotate(inv,center-(i?shift:V3{}))*(1/w.scale.x);
        f.grip[i][h]={rotate(inv,unit(along)),rotate(inv,unit(normal)),reach,press};
    };
    if(k==HeadPat){
        const auto head=point(1,6)+rotate(b.rotation*f.parts[1].head,p.target.reference[7].position-p.target.reference[6].position)*b.scale.x;
        if(diff<-.38f*span||diff>1.13f*span||p.crown<=0)return false;
        // Raise outside the silhouette, pass above the hair, then settle. Lift before withdrawing.
        const float over=ease(t,.94f,1.72f)*(1-ease(r,.4f,1.09f));
        const float touch=ease(t,1.61f,2.1f)*(1-ease(r,0,.46f));
        // Follow a curved strip across the crown. Ease the pressure on each return.
        const float sweep=std::sin(.78539816f*stroke);
        const float x=-5.5f+5.1f*nod,y=2.3f+1.9f*sweep;
        const float relief=ease(stroke,.98f,1.42f)-ease(stroke,1.45f,1.95f)
            +ease(stroke,3.29f,4.02f)-ease(stroke,4.12f,4.69f);
        const auto normal=unit(up+front*(.065f+.13f*nod)+right*(y*.014f));
        const float pad=1.81f+2.05f*ease(p.crown*b.scale.x/span,.68f,.9f);
        const auto crown=head+up*(p.crown*b.scale.x+pad-.006f*x*x)+right*y+front*x;
        const auto hover=crown+up*(.125f*span*(1-touch)+1.36f*relief*touch);
        const auto along=front-right*(1.37f-.28f*nod+.16f*sweep);
        set(0,1,hover,along-normal*dot(normal,along),normal*(-1.f),
            ease(t,.08f,1.15f)*(1-ease(r,.98f,end)),over);
        return true;
    }
    for(int h=0;h<2;++h){
        const float sign=h?1.f:-1.f;
        const auto out=right*sign;
        if(behind){
            const float lag=h?.14f:0.f;
            const float wrap=ease(phase,.89f+lag,1.69f+lag);
            const float load=ease(phase,1.55f,2.23f)-ease(phase,2.25f,2.94f);
            const auto shoulderTop=point(0,9+h*4)+up*((.132f-.102f*wrap-.024f*load)*span)
                +front*((.085f+.103f*wrap)*span)-out*((.052f+.028f*h)*span);
            // Follow the same femur as footwork. Scoop from outside once the knees rise.
            const int hip=16+4*h;
            const auto& ref=p.target.reference;
            const auto joint=origin[1]+rotate(b.rotation,ref[hip].position-ref[2].position)*b.scale.x;
            // Follow the upper leg through the mount instead of reaching directly for its seated position.
            const auto seated=seated_thigh(front,out,up);
            const auto thigh=unit((front*.21f-up)*(1-f.fold)+seated*f.fold);
            const float lengthCm=length(ref[hip+1].position-ref[hip].position)*b.scale.x;
            const auto across=unit(pose::cross(up,seated))*sign;
            const auto inward=unit(up-thigh*dot(up,thigh)-across*2.12f);
            const float clearance=2.38f+1.32f*ease(other/span,.99f,1.19f)
                +.62f*ease(p.thighRadius*b.scale.x/span,.19f,.23f);
            const auto sling=joint+thigh*(.50f*lengthCm)-inward*(p.thighRadius*b.scale.x+clearance);
            set(0,h,sling,pose::cross(thigh,inward)*sign-thigh*.61f,inward,ease(phase,.20f,1.04f),ease(phase,.91f,1.62f));
            const auto normal=unit(up*(-1.f+wrap*.59f)-front*wrap);
            set(1,h,shoulderTop,unit(pose::cross(normal,out)*sign-out*.34f),normal,
                ease(phase,.04f+lag,1.07f+lag),ease(phase,.43f+lag,1.28f+lag));
        }else if(k==BackHug){
            const float level=std::clamp(.37f*diff,-.08f*other,.14f*other)+(.09f*sign+.026f)*other;
            const auto waist=point(1,4)+front*(.186f*other)+out*(.035f*other)+up*level;
            const float lag=.21f*h;
            const auto palm=unit(front*(-1.f)-out*(h?.25f:.46f));
            set(0,h,waist,out*(-1.f)+front*(h?.25f:.46f)+up*(sign*.12f),palm,
                ease(t,.05f+lag,1.14f+lag)*(1-ease(r,.86f,end)),
                ease(t,.95f+lag,1.94f+lag)*(1-ease(r,.43f,1.24f)));
            // Approach from outside the wrapping arms, resting on the forearm rather than interlacing fingers.
            const float rest=ease(t,2.28f+lag,2.96f+lag)*(1-ease(r,0,.47f));
            const auto cover=waist+front*((std::max)(5.1f,.116f*small)+2.6f*(1-rest))+out*((h?.18f:.215f)*other)
                +up*((h?.058f:.026f)*small+1.35f*(1-rest));
            set(1,h,cover,out*(-1.f)+front*.29f-up*(h?.28f:.09f),palm,
                ease(t,.04f+lag,.82f+lag)*(1-ease(r,.93f,1.87f)),ease(t,1.31f+lag,2.54f+lag)*(1-ease(r,.16f,.85f)));
        }else if(stunt){
            const float reach=ease(phase,.04f+.08f*h,.87f+.08f*h);
            const float hold=ease(phase,.42f+.06f*h,1.13f);
            if(k==PartnerLift){
                // Brace both sides of the pelvis. The flyer opens their arms after liftoff.
                const auto waist=origin[1]+out*(.225f*other)+up*(.135f*other)-front*(.06f*other);
                set(0,h,waist,front+up*.32f,up*.69f-out,reach,hold);
                const float spread=ease(phase,1.27f+.16f*h,2.64f+.12f*h);
                const auto bracePoint=point(0,9+h*4)+up*(.095f*span);
                const auto wing=point(1,9+(1-h)*4)+(out*.80f+up*(.47f+.05f*balance)-front*.12f)*other;
                set(1,1-h,bracePoint+(wing-bracePoint)*spread,out*(.42f+spread)-front*(1-spread)+up*(.46f*spread),
                    up*(-1.f)+front*(.42f*spread),reach,hold);
                f.grip[1][1-h].freeHand=spread;
            }else if(!h){
                const auto nearShoulder=point(0,9),farShoulder=point(1,13);
                const float ratio=span/(span+other);
                const auto clasp=nearShoulder+(farShoulder-nearShoulder)*ratio-right*(.31f*small)+up*(.16f*small);
                set(0,0,clasp,up,front,reach,hold);
                set(1,1,clasp,up,front*(-1.f),reach,hold);
            }else{
                const auto back=point(1,4)+front*(.12f*other)+right*(.105f*other);
                set(0,1,back,right*(-1.f),unit(up-front*.54f),reach,hold);
                const auto sweep=point(1,9)+(right*.72f+front*.53f+up*(.27f-.47f*arc))*other;
                set(1,0,sweep,right+front*.72f,up*(-1.f),reach,hold);
            }
        }else{
            const float peak=ease(t,.78f,1.03f)*(1-ease(t,1.065f,1.35f));
            const auto hit=(origin[0]+origin[1])*.5f+right*(.43f*small);
            const auto hand=V3{hit.x,hit.y,(high+low)*.5f+small*(.26f+.12f*peak)};
            const float lead=h?-1.f:1.f;
            const float recoil=ease(t,1.06f,1.22f)*(1-ease(t,1.22f,1.44f));
            const auto mark=hand-front*(lead*(1-peak)*small*.21f)+up*(small*.095f*recoil);
            set(h,1-h,mark,up+right*(lead*.14f),front*lead,
                ease(t,.04f+.11f*h,.84f)*(1-ease(r,0,end)),ease(t,.39f+.12f*h,.97f)*(1-ease(r,0,.56f)));
        }
    }
    return true;
}

inline void footwork(const CrossRig& rig,Transform* data,CrossGripPose& cs,const Frame& f,int i,int h){
    const auto right=handhold::lateral(rig),front=pose::cross(right,axes[2]),up=axes[2],out=right*(h?1.f:-1.f);
    const int hip=16+4*h,knee=hip+1,foot=hip+2;
    V3 aim=cs[foot].position,pole=front+out*.09f;
    Q ankle=cs[foot].rotation;
    if(f.kind==BackHug||f.kind==HeadPat){
        const bool pat=f.kind==HeadPat;
        const bool stepFoot=h==(i?0:1);
        const float delay=i?(pat?.28f:.7f):0.f;
        const float step=ease(f.time,.14f+delay,.86f+delay)*(1-ease(f.release,i?.65f:.94f,i?1.36f:1.79f));
        const float lift=4*step*(1-step);
        const float stride=handhold::arm(rig,h)*(i?(pat?.063f:-.055f):.12f);
        if(stepFoot){
            aim=aim+(front*stride+out*1.55f)*step+up*(2.4f*lift);
            ankle=axis_angle(right,-6.f*lift)*ankle;
        }
        pole=front+out*(stepFoot?.26f:.16f);
    }else if(f.kind==PartnerLift&&i){
        const float thigh=length(rig.reference[knee].position-rig.reference[hip].position);
        const float shin=length(rig.reference[foot].position-rig.reference[knee].position);
        const auto target=cs[hip].position+unit(out*.22f-up-front*.12f)*thigh
            +unit(front*(h?-1.4f:-.54f)-up+out*.18f)*shin;
        aim=aim+(target-aim)*f.fold;
        pole=front+out*.34f;
        // Once the foot leaves its support, align its long axis with the leg's
        // sagittal plane. Preserve the shoe's own bind pitch and toe clearance.
        const auto shoe=rig.reference[foot+1].position-rig.reference[foot].position;
        const auto downAngle=std::atan2(-shoe.z,dot(front,shoe))/radians;
        const float pitch=std::clamp(66.f-downAngle,0.f,32.f);
        ankle=slerp(ankle,axis_angle(right,pitch)*rig.reference[foot].rotation,f.fold);
    }else if(f.kind==PartnerLift||f.kind==DanceDip||(!i&&f.kind==Piggyback)){
        const float step=ease(f.phase,.06f+.35f*h,.63f+.36f*h);
        const float span=handhold::arm(rig,h);
        const float stride=f.kind==DanceDip?(i?(h?-.44f:-.16f):(h?.21f:-.20f)):(h?.12f:-.12f);
        const auto base=rig.reference[foot].position;
        const auto landing=base+(front*stride+out*(f.kind==DanceDip?.20f:.12f))*span;
        aim=aim+(landing-aim)*step+up*(11*step*(1-step));
        ankle=slerp(ankle,rig.reference[foot].rotation,step);
        pole=front+out*.42f;
    }else if(f.kind==Piggyback&&i){
        const float u=length(product(cs[hip].scale,data[rig.index[knee]].position));
        const float v=length(product(cs[knee].scale,data[rig.index[foot]].position));
        const auto thigh=seated_thigh(front,out,up);
        const float kick=ease(f.phase,1.58f+.09f*h,2.32f)-ease(f.phase,2.34f,3.08f);
        const float swing=std::sin(1.94f*f.time+.9f*h)*ease(f.phase,2.54f,3.32f);
        const auto shin=unit(front*(-.33f-.12f*h-.30f*kick+.065f*swing)-up+out*(.09f+.05f*h));
        const auto target=cs[hip].position+thigh*u+shin*v;
        aim=aim+(target-aim)*f.fold;
        pole=pole+(thigh-shin-pole)*f.fold;
        ankle=slerp(ankle,axis_angle(right,22.f+6.f*h+11.f*kick-3.f*swing)*rig.reference[foot].rotation,f.fold);
    }
    carry::plant(rig,data,cs,h,f.weight,aim,pole,ankle);
}

inline bool solve(const CrossRig& rig,Transform* data,const Frame& f,int i){
    if(f.kind==Shake||f.kind==Talk){
        captured::apply(rig,data,f.motion[i],f.weight,f.clasp);
        return true;
    }
    if(f.weight<=0)return true;
    const auto& body=f.parts[i];
    CrossGripPose cs;
    carry::posture(rig,data,cs,body,f.weight,Q{});
    for(int h=0;h<2;++h)footwork(rig,data,cs,f,i,h);
    grip_component_pose(rig,data,cs);
    const auto right=handhold::lateral(rig),front=pose::cross(right,axes[2]),up=axes[2];
    for(int h=0;h<2;++h){
        const auto& g=f.grip[i][h];
        if(g.reach<=0){
            if(f.kind==HeadPat&&(i||!h)){
                // Small counter-swing from the existing idle, retaining its wrist and finger motion.
                const float reply=ease(f.time,i?.52f:.18f,i?1.73f:1.14f)*(1-ease(f.release,.38f,1.72f));
                const float swing=(i?(h?8.f:4.f):6.f)*reply+1.4f*std::sin(1.74f*f.time+h);
                const int u=9+h*4;
                const auto parent=cs[u-1].rotation;
                auto& q=data[rig.index[u]].rotation;
                q=unit(inverse(parent)*axis_angle(right,swing*f.weight)*parent*q);
            }
            continue;
        }
        const auto start=cs[9+h*4].position,out=right*(h?1.f:-1.f);
        const auto palm=handhold::anatomy(rig,h);
        const auto span=handhold::arm(rig,h);
        auto target=body.contact[h]-g.normal*palm.depth-g.direction*palm.radius;
        auto pole=out*.88f-up-front*.27f;
        auto open=start+(front*.48f+out*.26f-up*.28f)*span;
        if(f.kind==BackHug){
            open=start+(front*(i?.55f:.61f)+out*(i?.40f:.42f)-up*(i?.22f:.34f))*span;
            pole=out*(i?.68f:1.64f)-up*(i?1.4f:.58f)-front*.18f;
        }else if(f.kind==Piggyback){
            if(i){
                open=start+(front*.6f+out*.33f+up*.03f)*span;
                pole=out*.73f+up*.24f+front*.13f;
            }else{
                open=start+(out*.68f-up*.39f-front*.19f)*span;
                pole=out+up*(.50f+.46f*(1-g.press))-front*.77f;
            }
        }else if(f.kind==HeadPat){
            open=target-front*(span*.25f)+out*(span*.64f);
            pole=out*.94f-up*.41f-front*.18f;
        }else if(f.kind==HighFive){
            open=start+(front*.34f+up*.31f+out*.28f)*span;
        }
        const auto arc=4*g.press*(1-g.press);
        auto aim=open+(target-open)*g.press+out*(arc*span*.095f);
        if(f.kind==BackHug&&i)aim=aim+front*(arc*span*.18f);
        auto along=g.direction;
        if(f.kind==Piggyback&&!i){
            aim=aim+(out-front*.66f+up*.40f)*(.055f*span*arc);
            along=unit(g.direction*g.press+(out*.18f-up)*(1-g.press));
        }
        if(length(aim-start)>span*.979f)aim=start+unit(aim-start)*(span*.979f);
        if(!embrace::place_arm(rig,data,cs,h,aim,pole,along,g.normal,g.normal,g.reach,g.press))return false;
        const int upper=9+4*h;
        if(g.freeHand>0){
            auto& palmBone=data[rig.index[upper+2]];
            palmBone.rotation=slerp(palmBone.rotation,handhold::bind_local(rig,upper+2),.75f*g.freeHand);
        }
        auto& arm=data[rig.index[upper]];
        auto& fore=data[rig.index[upper+1]];
        unwindArm(handhold::bind_local(rig,upper),handhold::bind_local(rig,upper+1),
                  unit(product(arm.scale,fore.position)),unit(data[rig.index[upper+2]].position),arm.rotation,fore.rotation);
    }
    return true;
}
// Add motion to an already solved pose. Keep the original bend plane and
// wrist/ankle orientation instead of guessing an elbow or knee direction.
inline void pin_chain(const CrossRig& r,Transform* data,const CrossGripPose& before,
                      const CrossGripPose& after,int upper){
    const int mid=upper+1,end=upper+2;
    const auto start=after[upper].position;
    const auto first=before[mid].position-before[upper].position;
    const auto second=before[end].position-before[mid].position;
    const float a=length(first),b=length(second);
    const auto ray=before[end].position-start;
    const float distance=length(ray);
    if(a<.1f||b<.1f||distance<.1f)return;
    const auto dir=unit(ray);
    const auto old=unit(first+second);
    const auto bend=first-old*dot(first,old);
    const float reach=std::clamp(distance,std::abs(a-b)+.001f,a+b);
    const float x=(a*a-b*b+reach*reach)/(2*reach);
    const auto elbow=dir*x+rotate(grip_arc(old,dir,180.f),unit(bend))*
        std::sqrt((std::max)(0.f,a*a-x*x));
    // Near full extension the bend plane is undefined. Limit any correction.
    const auto arm=grip_arc(first,elbow,6.f)*before[upper].rotation;
    const auto fore=grip_arc(second,dir*reach-elbow,6.f)*before[mid].rotation;
    data[r.index[upper]].rotation=unit(inverse(after[r.parent[upper]].rotation)*arm);
    data[r.index[mid]].rotation=unit(inverse(arm)*fore);
    data[r.index[end]].rotation=unit(inverse(fore)*before[end].rotation);
}

inline float release_weight(const Frame& f){
    constexpr float ends[]{1.12f,1.74f,2.72f,2.66f,1.63f,1.57f,.72f,2.41f,2.35f,.94f,1.05f};
    return 1-ease(f.release,0,ends[f.kind]);
}
inline void respond(const CrossRig& rig,Transform* data,const Frame& f,int side){
    const int k=f.kind;
    if(k==Shake||k==Talk)return; // Recorded weight shifts already include the free arm.
    const float t=f.time-(side?.21f:0.f);
    const float amount=ease(t,0,k==HighFive?.38f:1.08f)*release_weight(f);
    if(amount<=0)return;
    const auto right=handhold::lateral(rig),up=axes[2],front=pose::cross(right,up);
    const bool carried=side&&(k==Piggyback||k==Bridal||k==PartnerLift);
    const bool braced=k==Bridal||k==Piggyback||k==DanceDip||k==PartnerLift;
    const float strength=amount*(braced?.58f:1.f);
    const float breath=std::sin(t*(side?1.73f:1.58f)+.35f*side);
    const float transfer=std::sin(t*.93f+.43f*side)*(side?-1.f:1.f);
    const float beat=k==HighFive?ease(t,.44f,.95f)-ease(t,.96f,1.37f):
        ease(t,.37f,1.38f)-ease(t,1.73f,2.68f);
    CrossGripPose pose;
    grip_component_pose(rig,data,pose);
    const auto before=pose;
    const float size=std::clamp(handhold::arm(rig,1)/48.f,.75f,1.3f);
    const auto shift=(right*(.66f*transfer)+front*(.35f*beat)+up*(.18f*breath-.30f-.26f*beat))*(strength*size);
    const auto local=rotate(inverse(pose[1].rotation),shift);
    auto& hip=data[rig.index[2]];
    hip.position=hip.position+V3{local.x/pose[1].scale.x,local.y/pose[1].scale.y,local.z/pose[1].scale.z};
    const auto turn=[&](int j,Q delta){
        auto& bone=data[rig.index[j]];
        const auto& parent=pose[rig.parent[j]];
        bone.rotation=unit(inverse(parent.rotation)*delta*before[j].rotation);
        pose[j]=grip_compose(parent,bone);
    };
    turn(2,axis_angle(front,strength*.72f*transfer));
    for(int j=3;j<=5;++j){
        const float w=strength*(j-2)/3.f;
        turn(j,axis_angle(right,w*(.85f*beat-.64f*breath))*axis_angle(front,-w*.91f*transfer)
             *axis_angle(up,w*(side?-1.f:1.f)*(.78f*beat+.64f*transfer)));
    }
    for(int h=0;h<2;++h){
        const int shoulder=8+h*4,thigh=16+h*4;
        turn(shoulder,axis_angle(front,(h?1.f:-1.f)*strength*(.84f*breath+.56f*beat)));
        pose[shoulder+1]=grip_compose(pose[shoulder],data[rig.index[shoulder+1]]);
        pose[thigh]=grip_compose(pose[2],data[rig.index[thigh]]);
        const bool freeArm=(k==Hands&&h==side)||(k==HeadPat&&(side||!h))||(k==HighFive&&h==side);
        if(!freeArm)pin_chain(rig,data,before,pose,shoulder+1);
        else{
            auto& arm=data[rig.index[shoulder+1]];
            arm.rotation=unit(inverse(pose[shoulder].rotation)*axis_angle(right,2.4f*strength*transfer)
                *pose[shoulder+1].rotation);
        }
        if(!carried)pin_chain(rig,data,before,pose,thigh);
        else if(k==Piggyback){
            auto& shin=data[rig.index[thigh+1]];
            shin.rotation=unit(inverse(pose[thigh].rotation)*axis_angle(right,2.5f*strength*std::sin(2.1f*t+.85f*h))
                *pose[thigh].rotation*shin.rotation);
        }
    }
}

struct Landmarks {
    uint64_t generation{},tick{};
    V3 eye{},wrist{};
    int gaze{};
    Q turn{};
};
inline Landmarks attend(const CrossRig& rig,Transform* data,const Frame& f,int side,const Landmarks& other){
    CrossGripPose cs;
    grip_component_pose(rig,data,cs);
    auto neck=cs[6];
    if(rig.upper_neck>=0)neck=grip_compose(neck,data[rig.upper_neck]);
    auto& head=data[rig.index[7]];
    const auto skull=grip_compose(neck,head);
    const auto& w=f.world[side];
    const auto right=handhold::lateral(rig),up=axes[2],front=pose::cross(right,up);
    const auto basis=unit(skull.rotation*inverse(rig.reference[7].rotation));
    const auto toWorld=[&](V3 v){return rotate(w.rotation,product(w.scale,v));};
    Landmarks result{};
    result.generation=f.generation;result.tick=f.tick;
    // Use pre-gaze points so that the two targets cannot chase each other.
    result.eye=toWorld(skull.position+rotate(basis,front*5.f+up*5.f));
    const int contactHand=f.kind==Shake?1:f.kind==DanceDip?side:1-side;
    result.wrist=toWorld(cs[11+4*contactHand].position);
    if(other.generation!=f.generation||other.tick>f.tick+50||f.tick>other.tick+150)return result;
    const auto& b=f.world[1-side];
    const V3 separation{float(b.x-w.x),float(b.y-w.y),float(b.z-w.z)};
    const float t=f.time-(side?.19f:0.f);
    const int k=f.kind;
    const float hold=release_weight(f);
    float hand=0;
    if(k==Hands)hand=1-ease(t,1.02f,1.86f);
    if(k==Shake)hand=(side?.86f:.48f)*(ease(t,.11f,.62f)-ease(t,.95f,1.54f));
    if(k==Talk)hand=.38f*(side?(ease(t,10,10.56f)-ease(t,11.24f,11.82f)):
                              (ease(t,2,2.62f)-ease(t,3.34f,3.93f)));
    if(k==HighFive)hand=ease(t,0,.35f)-ease(t,.97f,1.38f);
    if(k==HeadPat&&side)hand=.57f*(ease(t,.15f,.76f)-ease(t,1.43f,2.04f));
    if(k==DanceDip)hand=.65f*(1-ease(t,.66f,1.38f));
    const float beat=std::fmod((std::max)(0.f,t-2.6f),7.9f);
    const float glance=ease(beat,.32f,1.11f)-ease(beat,2.23f,3.13f);
    if(k==Hands||k==DanceDip){
        const float check=ease(beat,4.1f,4.72f)-ease(beat,5.25f,6.03f);
        hand=(std::max)(hand,check*(k==Hands?.85f:.49f));
    }
    const auto target=separation+other.eye*(1-hand)+other.wrist*hand-result.eye;
    const auto v=rotate(inverse(w.rotation*basis),target);
    // Side-by-side and over-shoulder looks must not turn through the back of the head.
    const float x=dot(v,front),y=dot(v,right),z=dot(v,up);
    float yaw=std::atan2(y,(std::max)(x,6.f))/radians;
    float pitch=std::atan2(z,(std::max)(10.f,std::hypot(x,y)))/radians;
    float attention=.81f+.19f*glance;
    if(k==Hands)attention=.38f+.53f*(std::max)(hand,glance);
    if(k==Hug)attention*=1-.84f*ease(t,1.18f,2.24f);
    if(k==BackHug||k==Piggyback){
        const bool behind=(k==BackHug&&side)||(k==Piggyback&&!side);
        if(behind){yaw=k==BackHug?-44.f:44.f;pitch=k==BackHug?6.f:10.f;}
        attention=.25f+.59f*(std::max)(glance,ease(t,.1f,.65f)-ease(t,.84f,2.14f));
    }
    if(k==HeadPat&&!side)pitch+=8.f;
    auto nod=[&](float start){return ease(t,start,start+.19f)-ease(t,start+.22f,start+.51f);};
    if(k==Shake)pitch-=5.f*nod(side?1.36f:1.21f);
    if(k==Talk){
        // Listener acknowledges the other actor's emphatic hand gestures.
        pitch-=side?6.f*nod(11.38f):5.f*nod(4.02f)+6.f*nod(15.23f);
        float away=side?5.91f:9.12f;
        yaw+=(side?17.f:-15.f)*(ease(t,away,away+.34f)-ease(t,away+.59f,away+.99f));
    }
    const float engage=ease(t,0,k==HighFive?.26f:.56f)*hold;
    const float lead=ease(t,.13f,k==HighFive?.52f:.89f)*hold;
    const float cap=k==HeadPat&&side?2.f:k==Hands?21.f:k==Hug?8.f:14.f;
    const float h=std::clamp(yaw*.56f,-cap,cap)*lead*attention;
    const float p=std::clamp(pitch*.52f,-(std::min)(cap,12.f),(std::min)(cap,12.f))*lead*attention;
    result.turn=axis_angle(up,h)*axis_angle(right,-p);
    head.rotation=unit(inverse(neck.rotation)*basis*result.turn*rig.reference[7].rotation);
    const auto pack=[](float degrees){return int(std::round(std::clamp(degrees*22.f,-540.f,540.f)))&65535;};
    result.gaze=int(unsigned(pack(yaw*engage*attention-h))|(unsigned(pack(pitch*engage*attention-p))<<16));
    return result;
}
} // namespace choreography
