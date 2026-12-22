// Standing bridal carry. Both poses are solved from the same clock and bind landmarks.
// Only the render copy is displaced. The two actor transforms stay on the ground.
namespace carry {
using namespace pose;
using handhold::World;
using handhold::ease;
struct Body {
    V3 hip,contact[2];
    Q torso,head;
};
struct Frame : embrace::Frame {
    float phase{},fold{};
    Q native[16]{};
    Body parts[2]{};
};
inline float spacing(const CrossRigs& pair,const World& a,const World& b){
    return .39f*(handhold::arm(pair.source,0)*a.scale.x+handhold::arm(pair.target,1)*b.scale.x);
}

inline bool plan(const CrossRigs& pair,const World& a,const World& b,Frame& f,const Transform* sample){
    const V3 up=axes[2],right=rotate(a.rotation,handhold::lateral(pair.source)),front=pose::cross(right,up);
    const V3 shift{float(b.x-a.x),float(b.y-a.y),float(b.z-a.z)};
    const auto gap=carry::spacing(pair,a,b);
    if(dot(front,rotate(b.rotation,handhold::lateral(pair.target)))>-.985f||
       std::abs(right.z)>.05f||std::abs(dot(shift,right))>4||std::abs(dot(shift,front)-gap)>4)return false;
    const auto& main=pair.source;
    const auto& guest=pair.target;
    const float span=handhold::arm(main,1)*a.scale.x,other=handhold::arm(guest,0)*b.scale.x;
    if(!(other>.76f*span&&other<1.31f*span&&std::abs(shift.z)<.18f*span))return false;
    for(const auto* w:{&a,&b}){
        auto s=w->scale;
        if(!(s.x>.01f&&std::abs(s.x-s.y)<.01f&&std::abs(s.x-s.z)<.01f))return false;
    }
    if(!sample)return false;
    const auto* bind=sample+24;
    for(int j=0;j<24;++j)if(!cross_transform_valid(sample[j])||!cross_transform_valid(bind[j]))return false;

    const auto lateral=handhold::lateral(main);
    const auto forward=pose::cross(lateral,up);
    // A short stagger supports the passenger. Both feet stay planted in the
    // actor frame, independent of the source clip's root motion and stance.
    const auto& ref=main.reference;
    const float halfHip=.5f*length(ref[20].position-ref[16].position);
    float standingHeight=ref[2].position.z;
    for(int h=0;h<2;++h){
        const int hip=16+4*h,knee=hip+1,ankle=hip+2;
        const float leg=length(ref[knee].position-ref[hip].position)+length(ref[ankle].position-ref[knee].position);
        const float sign=h?1.f:-1.f;
        const auto foot=lateral*(sign*(halfHip+.06f*leg))-forward*(sign*.045f*leg)+up*ref[ankle].position.z;
        f.parts[0].contact[h]=foot;
        const auto offset=foot-(ref[hip].position-ref[2].position);
        // Leave a little flex in the knee so weight changes don't lock the joint.
        const float vertical=std::sqrt((std::max)(0.f,.978f*leg*leg-offset.x*offset.x-offset.y*offset.y));
        standingHeight=(std::min)(standingHeight,offset.z+vertical);
    }
    const float t=(std::min)(f.time,3.5f)*(1-ease(f.release,0,3.2f));
    const float dip=ease(t,.36f,1.52f)-ease(t,1.60f,3.12f);
    const float lift=ease(t,1.36f,3.07f),settle=ease(t,2.75f,3.5f);
    const float breathe=settle*(std::sin(f.time*1.67f)+.31f*std::sin(.83f*f.time));
    f.phase=t;f.fold=ease(t,1.36f,2.45f);
    // Transfer weight over the lead foot, incline from the hips and keep the
    // clip's elbow bends and forearm rolls throughout the scoop.
    const float gather=ease(t,.27f,1.31f)-ease(t,1.72f,3.03f);
    const float glance=ease(t,.08f,.92f)-ease(t,2.07f,3.48f);
    const float load=ease(t,1.24f,1.81f)-ease(t,2.12f,2.93f);
    f.parts[0].hip=up*standingHeight+(lateral*(-.043f*gather+.033f*load+.009f*breathe)
        -forward*(.055f*dip+.023f*settle)-up*(.27f*dip+.003f*breathe))*(span/a.scale.x);
    const Q axis=unit(ref[0].rotation*inverse(bind[0].rotation));
    V3 points[16]{};
    for(int j=2;j<16;++j){
        const auto delta=sample[j].rotation*inverse(bind[j].rotation);
        const auto base=j==2?ref[j].rotation:axis*delta*inverse(axis)*ref[j].rotation;
        float pitch=9.f*gather;
        if(j<5)pitch*=.44f+.18f*(j-2);
        if(j==6||j==7)pitch=6.f*gather+8.f*glance;
        if(j>=9&&j<=11)pitch=3.f*gather;
        if(j>=13)pitch=10.f*gather+5.f*load;
        const auto turn=axis_angle(up,(j==6||j==7?-9.f*glance:-3.f*gather))*axis_angle(lateral,pitch);
        f.native[j]=unit(turn*base);
        if(j==2)continue;
        const int parent=main.parent[j];
        points[j]=points[parent]+rotate(f.native[parent]*inverse(ref[parent].rotation),ref[j].position-ref[parent].position);
    }
    const auto lead=[&](int j){return rotate(a.rotation,f.parts[0].hip+points[j])*a.scale.x;};
    const auto back=lead(10)*.36f+lead(11)*.64f;
    const auto kneeSupport=lead(14)*.23f+lead(15)*.77f;
    const float leg=length(guest.reference[17].position-guest.reference[16].position)*b.scale.x;
    const float depth=dot(front,back)+.08f*other;
    const float side=dot(right,kneeSupport)-.78f*leg;
    const float height=kneeSupport.z+pair.thighRadius*b.scale.x+1.7f-.22f*leg;
    const V3 seat=front*depth+right*side+up*height;
    const V3 start=shift+up*(guest.reference[2].position.z*b.scale.x-.26f*other*dip);
    // Draw the passenger in only as the back reclines, keeping heads apart during the dip.
    const auto passenger=start+(seat-start)*lift;
    auto& body=f.parts[1];
    body.hip=rotate(inverse(b.rotation),passenger-shift)*(1/b.scale.x);
    body.contact[1]=rotate(inverse(b.rotation),lead(9)-shift)*(1/b.scale.x);
    const auto sideB=handhold::lateral(guest),frontB=pose::cross(sideB,up);
    const float recline=ease(t,.92f,2.84f),turn=ease(t,.33f,2.27f);
    body.torso=axis_angle(up,7*turn)*axis_angle(frontB,-6*recline)*
        axis_angle(sideB,-61*recline+6*settle+.85f*breathe);
    body.head=axis_angle(up,32*turn+4*load)*axis_angle(frontB,-5*turn)*
        axis_angle(sideB,8*turn-39*recline+3*settle+1.2f*breathe);
    return true;
}

inline void plant(const CrossRig& r,Transform* data,CrossGripPose& cs,int h,float weight,V3 aim,V3 pole,Q ankle){
    const int hip=16+4*h,knee=hip+1,foot=hip+2;
    const auto start=cs[hip].position;
    const auto ray=[&](int j){return r.reference[j+1].position-r.reference[j].position;};
    const float u=length(product(cs[hip].scale,data[r.index[knee]].position));
    const float v=length(product(cs[knee].scale,data[r.index[foot]].position));
    const auto dir=unit(aim-start);
    const float reach=std::clamp(length(aim-start),std::abs(u-v)+.01f,(u+v)*.9999f);
    const float projection=(u*u-v*v+reach*reach)/(2*reach);
    const auto joint=start+dir*projection+unit(pole-dir*dot(dir,pole))*std::sqrt((std::max)(0.f,u*u-projection*projection));
    const auto upper=grip_arc(ray(hip),joint-start,180)*r.reference[hip].rotation;
    const auto lower=grip_arc(ray(knee),start+dir*reach-joint,180)*r.reference[knee].rotation;
    const auto blend=[&](int j,Q q){
        auto& local=data[r.index[j]].rotation;
        local=slerp(local,unit(q),weight);
    };
    blend(hip,inverse(cs[2].rotation)*upper);
    blend(knee,inverse(upper)*lower);
    blend(foot,inverse(lower)*ankle);
}

inline void leg(const CrossRig& r,Transform* data,CrossGripPose& cs,int h,float weight,float tuck,float lift){
    const int hip=16+4*h,knee=hip+1,foot=hip+2;
    const auto right=handhold::lateral(r),front=pose::cross(right,axes[2]),up=axes[2];
    const float u=length(product(cs[hip].scale,data[r.index[knee]].position));
    const float v=length(product(cs[knee].scale,data[r.index[foot]].position));
    const auto down=unit(front*(h?-.29f:-.075f)-up-right*(h?.08f:.17f));
    const auto thigh=unit(front+up*(.15f+(h?.12f:.22f)*lift)-right*(h?.11f:-.095f));
    const auto dangling=cs[hip].position+thigh*u+down*v;
    const auto pivot=cs[foot].position;
    const auto pole=front+(thigh-down-front)*tuck;
    const auto ankle=slerp(cs[foot].rotation,axis_angle(right,h?32.f:19.f)*r.reference[foot].rotation,tuck);
    plant(r,data,cs,h,weight,pivot+(dangling-pivot)*tuck,pole,ankle);
}

inline void posture(const CrossRig& r,Transform* data,CrossGripPose& cs,const Body& d,float weight,Q hips){
    grip_component_pose(r,data,cs);
    const auto& root=cs[1];
    const auto delta=rotate(inverse(root.rotation),d.hip-root.position);
    auto& pelvis=data[r.index[2]];
    const V3 local{delta.x/root.scale.x,delta.y/root.scale.y,delta.z/root.scale.z};
    pelvis.position=pelvis.position+(local-pelvis.position)*weight;
    const auto apply=[&](int j,Q turn){
        auto& q=data[r.index[j]].rotation;
        const auto& parent=cs[r.parent[j]];
        q=slerp(q,unit(inverse(parent.rotation)*turn*r.reference[j].rotation),weight);
        cs[j]=grip_compose(parent,data[r.index[j]]);
    };
    apply(2,hips);
    for(int j=3;j<=5;++j)apply(j,d.torso);
    apply(6,d.head);
    for(int h=0;h<2;++h){
        apply(8+4*h,d.torso*axis_angle(axes[2],(h?-1.f:1.f)*12.f));
        // Keep the original ankle transforms as floor anchors until liftoff.
        int hip=16+4*h;
        cs[hip]=grip_compose(cs[2],data[r.index[hip]]);
    }
}

// Keep the clip above the pelvis. Solve the legs through pickup, hold and release.
inline void carrier(const CrossRig& r,Transform* data,CrossGripPose& cs,const Frame& f,float weight){
    grip_component_pose(r,data,cs);
    const Transform feet[]{cs[18],cs[22]};
    const auto& root=cs[1];
    const auto offset=rotate(inverse(root.rotation),f.parts[0].hip-root.position);
    const V3 local{offset.x/root.scale.x,offset.y/root.scale.y,offset.z/root.scale.z};
    auto& hip=data[r.index[2]].position;
    hip=hip+(local-hip)*weight;
    for(int j=2;j<16;++j){
        auto parent=j==2?root.rotation:f.native[r.parent[j]];
        if(j==7&&r.upper_neck>=0)parent=parent*data[r.upper_neck].rotation;
        auto& q=data[r.index[j]].rotation;
        const float w=j>=8&&j<16?(j<12?ease(f.phase,.12f,1.32f):ease(f.phase,.29f,1.54f)):weight;
        q=slerp(q,unit(inverse(parent)*f.native[j]),w);
    }
    grip_component_pose(r,data,cs);
    const auto side=handhold::lateral(r),forward=pose::cross(side,axes[2]);
    const float plantWeight=ease(f.phase,.07f,.55f);
    for(int h=0;h<2;++h){
        const int foot=18+4*h;
        const float step=h?ease(f.phase,.53f,1.16f):ease(f.phase,.07f,.57f);
        const float lift=4*step*(1-step);
        auto aim=feet[h].position+(f.parts[0].contact[h]-feet[h].position)*step;
        aim.z+=2.7f*lift;
        const auto toe=r.reference[foot+1].position-r.reference[foot].position;
        const float yaw=std::atan2(dot(toe,side),dot(toe,forward))/radians;
        const auto turn=axis_angle(axes[2],(h?8.f:-8.f)-yaw);
        const auto ankle=slerp(feet[h].rotation,turn*r.reference[foot].rotation,step);
        const auto pole=forward+side*(h?.14f:-.14f);
        plant(r,data,cs,h,plantWeight,aim,pole,ankle);
        auto& toes=data[r.index[foot+1]].rotation;
        toes=slerp(toes,handhold::bind_local(r,foot+1),step);
    }
}

// Two asymmetric arm gestures in the seated actor's frame. Establish the
// humerus and elbow plane first. Only trim the reach of the over-shoulder arm.
inline void gesture(const CrossRig& r,Transform* data,CrossGripPose& cs,const Frame& f,int h){
    const float w=ease(f.phase,h?.35f:.46f,h?1.51f:1.98f);
    if(w<=0)return;
    const auto side=handhold::lateral(r),up=axes[2],front=pose::cross(side,up);
    const float rest=h?ease(f.phase,1.55f,2.80f):ease(f.phase,1.25f,3.35f);
    const float breath=std::sin(f.time*1.67f-.38f)*rest;
    const int u=9+h*4,e=u+1,p=e+1;
    const auto ray=[&](int j){return r.reference[j+1].position-r.reference[j].position;};
    auto upper=h?unit(side+front*(-.40f+.70f*rest)+up*(.30f-.11f*rest)):
        unit(side*(-.24f)+front*(.28f+.64f*rest)-up*(1.f-.32f*rest));
    auto lower=h?unit(front*(.18f+.82f*rest)+side*(1.f-.40f*rest)-up*(.15f+.04f*rest)):
        unit(front+side*(.48f+.49f*rest)+up*(.69f-.59f*rest+.025f*breath));
    if(h){
        const auto shoulder=f.parts[1].contact[1];
        const auto crook=shoulder+side*3.f+up*5.f-front*6.f;
        upper=rotate(grip_arc(upper,crook-cs[u].position,24.f*rest),upper);
        const auto elbow=cs[u].position+upper*length(ray(u));
        const auto shoulderAim=shoulder+side*12.f+up*3.f+front*12.f;
        lower=rotate(grip_arc(lower,shoulderAim-elbow,18.f*rest),lower);
    }
    const auto bend=unit(pose::cross(upper,lower));
    const auto hinge=unit(pose::cross(ray(u),front));
    const auto orient=[&](int j,V3 dir){
        return unit(cross_axes(dir,bend)*inverse(cross_axes(ray(j),hinge))*r.reference[j].rotation);
    };
    auto& a=data[r.index[u]].rotation;
    auto& b=data[r.index[e]].rotation;
    auto& c=data[r.index[p]].rotation;
    const auto arm=orient(u,upper),forearm=orient(e,lower);
    a=slerp(a,unit(inverse(cs[u-1].rotation)*arm),w);
    b=slerp(b,unit(inverse(arm)*forearm),w);
    c=slerp(c,handhold::bind_local(r,p),w);
}
inline bool solve(const CrossRig& r,Transform* data,const Frame& f,int i){
    const float weight=ease(f.phase,.07f,1.19f);
    if(weight<=0)return true;
    CrossGripPose cs;
    if(i==0)carrier(r,data,cs,f,weight);
    else {
        const auto side=handhold::lateral(r);
        const auto& body=f.parts[1];
        posture(r,data,cs,body,weight,axis_angle(side,-32.f*f.fold));
        auto& head=data[r.index[7]].rotation;
        Q neck=cs[6].rotation;
        if(r.upper_neck>=0)neck=neck*data[r.upper_neck].rotation;
        head=slerp(head,unit(inverse(neck)*body.head*r.reference[7].rotation),weight);
        for(int h=0;h<2;++h)leg(r,data,cs,h,weight,f.fold,ease(f.phase,1.58f,3.07f));
        grip_component_pose(r,data,cs);
        for(int h=0;h<2;++h)gesture(r,data,cs,f,h);
    }
    grip_component_pose(r,data,cs);
    for(int h=0;h<2;++h){
        const auto palm=handhold::anatomy(r,h);
        const int wrist=11+4*h;
        const auto normal=rotate(cs[wrist].rotation*inverse(r.reference[wrist].rotation),palm.normal);
        embrace::touch(r,data,cs,h,weight,.55f*f.fold,normal);
    }
    return true;
}
} // namespace carry
