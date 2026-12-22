// Included in choreography. Source motion is in a shared metric frame, with A facing -X.
namespace captured {
#include "WuWaLiveCaptured.inl"
struct Pose {
    Q rotation[24]{};
    V3 hip{};
};
struct Body {
    const CrossRig& r;
    Pose& result;
    V3 joint[24]{};
    Q delta[24]{};
    V3 pad{};
    void turn(int j,Q q){
        const int parent=r.parent[j];
        const auto& ref=r.reference;
        joint[j]=joint[parent]+rotate(delta[parent],ref[j].position-ref[parent].position);
        delta[j]=unit(q);
        result.rotation[j]=unit(delta[j]*ref[j].rotation);
    }
    void point(int j,V3 dir){
        const auto q=delta[r.parent[j]];
        const auto bone=r.reference[j+1].position-r.reference[j].position;
        turn(j,grip_arc(rotate(q,bone),dir,180)*q);
    }
    void sample(const short (*clip)[2][27][3],float frame,int side,Q basis,V3 travel,float contact){
        V3 p[27];
        for(int j=0;j<27;j++){
            // A offers the hand first. B catches up before either palm closes.
            float sampleTime=frame;
            if(clip==shake&&side&&(j==14||j==15||j==25))
                sampleTime-=2.7f*ease(frame,0,7)*(1-ease(frame,9,17));
            const int key=int(sampleTime);
            auto read=[&](int i){
                const auto& v=clip[i][side][j];
                return rotate(basis,V3{-float(v[0]),-float(v[1]),float(v[2])}*.01f);
            };
            const auto start=read(key);
            p[j]=start+(read(key+1)-start)*(sampleTime-key);
        }
        const auto up=unit(p[5]-p[2]);
        auto bind=inverse(cross_axes(pose::cross(handhold::lateral(r),axes[2]),axes[2]));
        auto pelvis=cross_axes(pose::cross(p[20]-p[16],axes[2]),axes[2])*bind;
        auto chest=cross_axes(pose::cross(p[13]-p[9],up),up)*bind;
        turn(2,pelvis);
        joint[2]=travel;
        for(int j=3;j<=5;j++)turn(j,slerp(pelvis,chest,(j-2)/3.f));
        auto facing=rotate(basis,axes[0])*(side?-1.f:1.f);
        auto direction=unit(p[26]-p[7]);
        auto head=cross_axes(facing*.36f+direction*.64f,axes[2])*bind;
        turn(6,slerp(chest,head,.45f));turn(7,head);
        for(int h=0;h<2;h++){
            const int arm=9+4*h,leg=16+4*h;
            turn(arm-1,chest);
            // Retarget the upper arm in the chest frame. A narrower shoulder
            // span otherwise folds the elbow inside the ribs on withdrawal.
            const auto outside=rotate(chest,handhold::lateral(r))*(h?1.f:-1.f);
            auto upper=unit(p[arm+1]-p[arm]);
            if(clip==shake){
                const float outward=.23f;
                upper=unit(upper+outside*(std::max)(0.f,outward-dot(upper,outside)));
            }
            point(arm,upper);
            point(arm+1,p[arm+2]-p[arm+1]);
            const auto palm=handhold::anatomy(r,h);
            // Short hand markers are noisy. Retain part of the forearm heading.
            auto dir=unit(unit(p[24+h]-p[arm+2])*.56f+unit(p[arm+2]-p[arm+1])*.44f);
            auto hand=grip_arc(rotate(delta[arm+1],palm.axis),dir,180)*delta[arm+1];
            if(h&&contact>0){
                const auto forward=rotate(basis,axes[0])*(side?-1.f:1.f);
                const auto normal=pose::cross(forward,axes[2]);
                auto grip=cross_axes(forward,normal)*inverse(cross_axes(palm.axis,palm.normal));
                hand=slerp(hand,grip,contact);
            }
            turn(arm+2,hand);
            if(h)pad=rotate(hand,palm.axis*palm.radius+palm.normal*palm.depth);
            point(leg,p[leg+1]-p[leg]);point(leg+1,p[leg+2]-p[leg+1]);
            auto foot=p[leg+3]-p[leg+2];foot.z=0;
            // Near vertical toe-off the projected heading is undefined.
            auto heading=unit(foot+facing*(std::max)(0.f,8.f-length(foot)));
            turn(leg+2,cross_axes(heading,axes[2])*bind);
            turn(leg+3,delta[leg+2]);
        }
        const float lift=(std::min)(r.reference[19].position.z,r.reference[23].position.z)
                        -(std::min)(joint[19].z,joint[23].z);
        for(auto& pos:joint)pos.z+=lift;
        result.hip=joint[2];
    }
    void reach(V3 target,float weight){
        const auto e=joint[14]-joint[13],w=joint[15]-joint[13];
        auto goal=w+(target-pad-joint[15])*weight;
        float d=length(goal),a=length(e),b=length(w-e);
        if(d<=std::abs(a-b)||d>=a+b)return;
        const auto axis=unit(goal),old=unit(w);
        const auto out=rotate(delta[5],handhold::lateral(r));
        const auto front=pose::cross(out,rotate(delta[5],axes[2]));
        // Preserve the wrist constraint while swivelling the elbow away from the torso.
        const auto pole=out*.95f-axes[2]-front*.22f;
        const auto captured=rotate(grip_arc(old,axis,180),unit(e-old*dot(e,old)));
        const auto guided=unit(pole-axis*dot(pole,axis));
        auto bend=unit(captured*(1-.76f*weight)+guided*(.76f*weight));
        if(length(bend)<.9f)return;
        float x=(d*d+a*a-b*b)/(2*d);
        auto elbow=axis*x+bend*std::sqrt((std::max)(0.f,a*a-x*x));
        point(13,elbow);point(14,goal-elbow);
    }
};
inline bool plan(const CrossRigs& pair,const World* w,int kind,float t,V3 shift,V3 front,
                 float size,Pose* goal,float& grip){
    const auto clip=kind==Shake?shake:talk;
    const float frame=std::clamp((t-.35f)*30.f,0.f,kind==Shake?75.5f:521.25f);
    grip=kind==Shake?ease(frame,13.25f,20.75f)*(1-ease(frame,48,54.5f)):0;
    const auto stage=cross_axes(front,axes[2]);
    Body body[]={{pair.source,goal[0]},{pair.target,goal[1]}};
    V3 center{},anchor[2];
    float radius[2];
    for(int i=0;i<2;i++){
        const auto& actor=w[i];
        const auto basis=inverse(actor.rotation)*stage;
        auto travel=[&](int k){
            const auto& root=clip[k][i][2];
            return V3{float(clip[0][i][2][0]-root[0]),float(clip[0][i][2][1]-root[1]),0};
        };
        const int key=int(frame);
        const auto path=travel(key)+(travel(key+1)-travel(key))*(frame-key);
        auto& b=body[i];
        const auto hip=b.r.reference[2].position+rotate(basis,path)*(.01f*size/actor.scale.x);
        b.sample(clip,frame,i,basis,hip,grip);
        if(grip<=0)continue;
        auto world=[&](V3 p){return (i?shift:V3{})+rotate(actor.rotation,p+b.pad)*actor.scale.x;};
        center=center+world(b.joint[15])*.5f;
        anchor[i]=world(b.joint[13]);
        radius[i]=handhold::arm(b.r,1)*actor.scale.x*.985f;
    }
    if(grip<=0)return true;
    const auto ray=anchor[1]-anchor[0];
    const float sum=radius[0]+radius[1];
    // Clip the captured contact to the overlap of both arm reach spheres.
    const auto inside=anchor[0]+ray*(radius[0]/sum);
    float lo=0,hi=1;
    for(int j=0;j<12;j++){
        const float mid=(lo+hi)*.5f;
        auto q=inside+(center-inside)*mid;
        if(length(q-anchor[0])<=radius[0]&&length(q-anchor[1])<=radius[1])lo=mid;else hi=mid;
    }
    for(int i=0;i<2;i++){
        auto target=length(ray)>=sum?anchor[i]+unit(ray)*(i?-radius[i]:radius[i]):inside+(center-inside)*lo;
        body[i].reach(rotate(inverse(w[i].rotation),target-(i?shift:V3{}))*(1/w[i].scale.x),grip);
    }
    return true;
}
inline void apply(const CrossRig& r,Transform* data,const Pose& goal,float weight,float grip){
    if(weight<=0)return;
    auto& root=data[r.index[0]];
    root.rotation=slerp(root.rotation,r.reference[0].rotation,weight);
    root.position=root.position+(r.reference[0].position-root.position)*weight;
    auto& base=data[r.index[1]];
    base.rotation=slerp(base.rotation,handhold::bind_local(r,1),weight);
    auto shift=rotate(inverse(r.reference[0].rotation),goal.hip-r.reference[2].position+
                       r.reference[1].position-r.reference[0].position);
    base.position=base.position+(shift-base.position)*weight;
    for(int j=2;j<24;j++){
        auto& q=data[r.index[j]].rotation;
        int p=r.parent[j];
        auto parent=p==1?r.reference[1].rotation:goal.rotation[p];
        if(j==7&&r.upper_neck>=0)parent=parent*data[r.upper_neck].rotation;
        q=slerp(q,unit(inverse(parent)*goal.rotation[j]),weight);
    }
    if(grip>0){
        CrossGripPose cs;
        grip_component_pose(r,data,cs);
        handhold::Target g{};
        g.halfDepth=handhold::anatomy(r,1).depth;
        handhold::fingers(r,data,cs,1,g,1.96f,-1,grip*weight);
    }
}
}


