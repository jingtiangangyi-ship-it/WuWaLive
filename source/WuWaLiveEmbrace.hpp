// Component-space targets for both performers. Positions are centimetres.
namespace embrace {
using namespace pose;
using handhold::World;
using handhold::ease;
struct Body {
    V3 back,normal; // Partner's spine and inward surface normal, in our space.
    float width,band,lean,roll,high;
};
struct Frame : handhold::Frame {
    Body body[2]{};
};
inline float width(const CrossRig& r){
    return length(r.reference[13].position-r.reference[9].position);
}
inline float spacing(const CrossRigs& pair,const World& a,const World& b){
    const auto reach=[](const CrossRig& r,float scale){
        // The bind pelvis has a forward offset on several rigs. Idle feet are centred
        // on the mesh origin, so that offset must not set the distance between actors.
        return scale*(.27f*handhold::arm(r,1)+.12f*width(r));
    };
    return reach(pair.source,a.scale.x)+reach(pair.target,b.scale.x);
}
inline Q bend(V3 right,V3 front,float lean,float roll){
    return axis_angle(front,-roll)*axis_angle(right,lean);
}
inline bool plan(const CrossRigs& pair,const World& a,const World& b,Frame& f){
    const auto right=rotate(a.rotation,handhold::lateral(pair.source));
    const auto front=pose::cross(right,axes[2]);
    const V3 shift{float(b.x-a.x),float(b.y-a.y),float(b.z-a.z)};
    if(dot(right,rotate(b.rotation,handhold::lateral(pair.target)))>-.985f||
       std::abs(right.z)>.05f||std::abs(dot(shift,right))>4.f||
       std::abs(dot(shift,front)-embrace::spacing(pair,a,b))>4.f)return false;
    const float t=f.time,rel=f.release;
    float shoulder[2],widths[2];
    for(int i=0;i<2;++i){
        const auto& w=i?b:a;
        const auto& r=i?pair.target:pair.source;
        const float s=w.scale.x;
        if(!(s>.01f&&std::abs(s-w.scale.y)<.01f&&std::abs(s-w.scale.z)<.01f))return false;
        widths[i]=width(r)*s;
        shoulder[i]=(i?shift.z:0)+s*(r.reference[9].position.z+r.reference[13].position.z)*.5f;
    }
    const float diff=shoulder[0]-shoulder[1];
    const float span=(std::min)(handhold::arm(pair.source,1)*a.scale.x,handhold::arm(pair.target,0)*b.scale.x);
    if(!(std::abs(diff)<.69f*span&&std::abs(shift.z)<.21f*span))return false;
    const int upper=diff<-.10f*span?1:0;
    for(int i=0;i<2;++i){
        const auto& w=i?b:a;
        const auto& other=i?a:b;
        const auto& r=i?pair.target:pair.source;
        auto& d=f.body[i];
        const auto lateral=handhold::lateral(r),forward=pose::cross(lateral,axes[2]);
        const float settle=ease(t,.38f+.23f*i,2.53f+.15f*i)*(1-ease(rel,.48f,1.94f));
        const float breathe=ease(t,2.45f,3.2f)*std::sin(1.69f*t+.36f*i);
        d.high=upper==i?1.f:-1.f;
        d.lean=settle*(10.7f+.52f*breathe+std::clamp((i?-diff:diff)/span*7.f,-2.f,4.f));
        const float squeeze=ease(t,2.6f+.29f*i,3.21f+.29f*i)-ease(t,3.48f+.29f*i,4.39f+.29f*i);
        d.lean+=settle*1.45f*squeeze;
        d.roll=settle*(9.6f+.8f*breathe+.6f*squeeze);
        // Predict this back once, for the opposite actor. Do not chase a previous frame.
        const auto q=bend(lateral,forward,d.lean,d.roll);
        const auto pivot=r.reference[3].position;
        const auto shoulders=(r.reference[9].position+r.reference[13].position)*.5f;
        const auto hips=r.reference[2].position;
        const auto center=pivot+rotate(q,shoulders-pivot)-forward*dot(hips,forward);
        const auto inv=inverse(other.rotation);
        auto& partner=f.body[1-i];
        partner.back=rotate(inv,shift*(i?1.f:-1.f)+rotate(w.rotation,center*w.scale.x))*(1/other.scale.x);
        partner.normal=rotate(inv,rotate(w.rotation,rotate(q,forward)));
        partner.width=widths[i]/other.scale.x;
        const float level=(i?-diff:diff)*.46f;
        partner.band=std::clamp(-.41f*widths[i]-.34f*d.high*widths[i]-level,
            -1.12f*widths[i],-.045f*widths[i])/other.scale.x;
    }
    return true;
}

inline void touch(const CrossRig& r,Transform* data,CrossGripPose& cs,int h,float weight,float close,V3 normal){
    const auto palm=handhold::anatomy(r,h);
    const int wrist=11+4*h;
    const auto delta=cs[wrist].rotation*inverse(r.reference[wrist].rotation);
    const auto axis=rotate(delta,palm.axis);
    const auto center=cs[wrist].position+axis*palm.radius;
    for(int d=0;d<5;++d){
        const int base=24+h*15+3*d,tip=d?r.tip_index[h*4+d-1]:-1;
        const int extra=tip>=0?1:0;
        const auto index=[&](int k){return k==3?tip:r.index[base+k];};
        const auto ref=[&](int k)->const Transform&{
            return k==3?r.tip_reference[h*4+d-1]:r.reference[base+k];
        };
        Q saved[4];
        for(int k=0;k<3+extra;++k){
            auto& local=data[index(k)].rotation;
            saved[k]=local;
            local=k==3?unit(inverse(ref(2).rotation)*ref(3).rotation):handhold::bind_local(r,base+k);
            if(k<extra)continue;
            const auto ray=k<2+extra?ref(k+1).position-ref(k).position:ref(k).position-ref(k-1).position;
            const auto hinge=rotate(inverse(ref(k).rotation),unit(pose::cross(ray,palm.normal)));
            const float fold=d?((k==extra?3.f:6.f)+d*.7f):4.f;
            local=unit(local*axis_angle(hinge,fold*(.38f+.62f*close)));
        }
        if(close>0){
            grip_component_pose(r,data,cs);
            const auto pad=extra?grip_pad(cs[base+2],grip_compose(cs[base+2],data[tip])):grip_pad(cs[base+1],cs[base+2]);
            const float depth=(d?.38f:-.25f)*palm.depth;
            const float error=std::clamp(depth-dot(pad-center,normal),-3.2f,3.2f);
            grip_solve_digit(r,data,cs,h,d,pad+normal*error,close);
        }
        for(int k=0;k<3+extra;++k){
            auto& q=data[index(k)].rotation;
            q=slerp(saved[k],q,weight);
        }
    }
}

inline bool place_arm(const CrossRig& r,Transform* data,CrossGripPose& cs,int h,V3 aim,V3 pole,
                      V3 direction,V3 normal,V3 surface,float lift,float press){
    const int upper=9+4*h,elbow=upper+1,wrist=upper+2;
    const auto palm=handhold::anatomy(r,h);
    const auto start=cs[upper].position;
    const float u=length(cs[elbow].position-start),v=length(cs[wrist].position-cs[elbow].position);
    const auto ray=[&](int j){return r.reference[j+1].position-r.reference[j].position;};
    const auto palmTurn=cross_axes(direction,normal)*inverse(cross_axes(palm.axis,palm.normal));
    const auto hand=unit(palmTurn*r.reference[wrist].rotation);
    const auto neutral=handhold::bind_local(r,wrist);
    const auto relaxed=rotate(palmTurn,unit(ray(elbow)));
    const auto pad=palm.axis*palm.radius+palm.normal*palm.depth;
    const auto contact=aim+rotate(palmTurn,pad);
    Q armQ,foreQ,wristQ;
    for(int pass=0;pass<2;++pass){
        const auto dir=unit(aim-start);
        const float reach=length(aim-start);
        if(!(reach>std::abs(u-v)+.01f))return false;
        // Move the elbow towards a neutral wrist within its existing outward lane.
        const auto plane=unit(pole-dir*dot(dir,pole));
        const auto prefer=dir*dot(dir,relaxed)-relaxed;
        const auto bendAxis=unit(plane+prefer*(.34f*press));
        const float projected=(u*u-v*v+reach*reach)/(2*reach);
        const auto joint=start+dir*projected+bendAxis*std::sqrt((std::max)(0.f,u*u-projected*projected));
        const auto upperDir=unit(joint-start),lowerDir=unit(aim-joint);
        armQ=unit(cross_axes(upperDir,lowerDir)*inverse(cross_axes(ray(upper),ray(elbow)))*r.reference[upper].rotation);
        foreQ=unit(grip_arc(ray(elbow),lowerDir,180.f)*r.reference[elbow].rotation);
        const auto roll=unit(hand*inverse(foreQ*neutral));
        const auto proj=lowerDir*dot(V3{roll.x,roll.y,roll.z},lowerDir);
        foreQ=unit(Q{proj.x,proj.y,proj.z,roll.w}*foreQ);
        wristQ=unit(inverse(foreQ)*hand);
        const float angle=2*std::acos((std::min)(1.f,std::abs((wristQ*inverse(neutral)).w)))/radians;
        if(angle<=59.f)break;
        wristQ=slerp(neutral,wristQ,59.f/angle);
        if(pass||press<=0)break;
        // Recompute the wrist from the clamped palm so that the pad stays on its mark.
        const auto actual=foreQ*wristQ*inverse(r.reference[wrist].rotation);
        aim=aim+(contact-rotate(actual,pad)-aim)*press;
        if(length(aim-start)>(u+v)*.984f)aim=start+unit(aim-start)*((u+v)*.984f);
    }
    const auto blend=[&](int j,Q q){
        auto& local=data[r.index[j]].rotation;
        local=slerp(local,unit(q),lift);
    };
    blend(upper,inverse(cs[upper-1].rotation)*armQ);
    blend(elbow,inverse(armQ)*foreQ);
    blend(wrist,wristQ);
    grip_component_pose(r,data,cs);
    touch(r,data,cs,h,lift,press,surface);
    return true;
}

// Bend each elbow out of the opposing arm's lane without changing either segment length.
inline bool arm(const CrossRig& r,Transform* data,CrossGripPose& cs,const Frame& f,int i,int h){
    const auto& d=f.body[i];
    const int upper=9+4*h,elbow=upper+1,wrist=upper+2;
    const float sign=h?1.f:-1.f,t=f.time,rel=f.release,delay=.27f*i+.14f*(1-h);
    const float lift=ease(t,.12f+delay,1.24f+delay)*(1-ease(rel,.91f+.04f*i,1.91f+.07f*i));
    if(lift<=0)return true;
    const float around=ease(t,1.13f+delay,2.53f+delay)*(1-ease(rel,.16f+.04f*i,.97f+.04f*i));
    const float press=ease(t,2.43f+delay,2.86f+delay)*(1-ease(rel,0,.27f));
    const auto right=handhold::lateral(r),front=pose::cross(right,axes[2]),out=right*sign,up=axes[2];
    const auto palm=handhold::anatomy(r,h);
    const auto start=cs[upper].position;
    const float u=length(cs[elbow].position-start),v=length(cs[wrist].position-cs[elbow].position);
    const float span=u+v;
    const auto tangent=unit(out-d.normal*dot(d.normal,out));
    const auto surface=unit(d.normal-tangent*.22f);
    const auto vertical=unit(up-surface*dot(up,surface));
    const auto across=unit(pose::cross(vertical,surface))*sign;
    // The first arm settles slightly higher. Let the second palm follow the
    // partner's breathing without crossing into the other elbow's path.
    const float settle=press*(1-ease(rel,0,.23f));
    const float level=sign*.073f*d.width*settle+.34f*settle*std::sin(1.69f*t+.36f*(1-i));
    const auto along=unit(across+vertical*(.16f+.10f*d.high));
    const auto back=d.back+up*(d.band+level)+tangent*(.27f*d.width)-d.normal*((.28f+.055f*d.high)*d.width);
    const auto contact=back-surface*(palm.depth+.55f*(1-press))-along*palm.radius;
    const float lane=d.high*span*.155f;
    const auto open=start+front*(.62f*span)+out*(.27f*span)+up*(lane-.13f*span);
    const float arc=4*around*(1-around);
    auto aim=open+(contact-open)*around+out*(.19f*span*arc)+up*(.35f*lane*arc);
    const auto dir=unit(aim-start);
    const float distance=length(aim-start);
    if(!(distance>std::abs(u-v)+.3f&&distance<span*1.13f))return false;
    const float reach=(std::min)(distance,span*.973f);
    if(around>.99f&&distance-reach>2.6f)return false;
    aim=start+dir*reach;
    const auto pole=out*(1.15f+.38f*d.high)-up*(.91f-.47f*d.high)-front*.32f;
    const auto normal=unit(out*(-1+around)+surface*around);
    const auto direction=unit((front+up*.19f)*(1-around)+along*around);
    return place_arm(r,data,cs,h,aim,pole,direction,normal,surface,lift,press);
}

inline bool solve(const CrossRig& r,Transform* data,const Frame& f,int i){
    const auto& d=f.body[i];
    const float t=f.time,rel=f.release;
    const float poseWeight=ease(t,.11f+.20f*i,1.5f+.22f*i)*(1-ease(rel,.83f,1.98f));
    if(poseWeight<=0)return true;
    const auto right=handhold::lateral(r),front=pose::cross(right,axes[2]);
    CrossGripPose cs;
    grip_component_pose(r,data,cs);
    const auto target=[&](int j,Q rotation){
        auto& local=data[r.index[j]].rotation;
        local=slerp(local,unit(inverse(cs[r.parent[j]].rotation)*rotation*r.reference[j].rotation),poseWeight);
        cs[j]=grip_compose(cs[r.parent[j]],data[r.index[j]]);
    };
    const auto turn=bend(right,front,d.lean,d.roll);
    target(3,turn);
    target(4,turn);
    target(5,turn);
    const float rest=ease(t,.64f+.18f*i,2.36f)*(1-ease(rel,.41f,1.67f));
    const auto head=axis_angle(axes[2],-18.f*rest)*bend(right,front,rest*(5.f+3.f*d.high),rest*17.f);
    target(6,head);
    for(int h=0;h<2;++h){
        const auto gather=ease(t,.32f+.22f*i,1.88f)*(1-ease(rel,.5f,1.65f));
        target(8+h*4,axis_angle(axes[2],(h?-1.f:1.f)*12.f*gather)*turn);
    }
    grip_component_pose(r,data,cs);
    return arm(r,data,cs,f,i,0)&&arm(r,data,cs,f,i,1);
}
} // namespace embrace

