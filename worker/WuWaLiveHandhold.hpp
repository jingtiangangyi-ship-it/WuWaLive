// Included in wuwa_live_native_bones. All lengths are centimetres.
namespace handhold {
using namespace pose;
struct World {
    double x,y,z;
    Q rotation;
    V3 scale;
};
static_assert(sizeof(World)==56);
struct Target {
    V3 wrist,normal,direction,up,right,front;
    float halfDepth;
};
struct Frame {
    uint64_t generation{},tick{};
    float time{},release{-1};
    Target side[2]{};
};

inline float ease(float t,float start,float end){
    return smooth_weight((t-start)/(end-start));
}
inline V3 lateral(const CrossRig& r){
    auto v=r.reference[20].position-r.reference[16].position;
    v.z=0;
    return unit(v);
}
struct Palm {
    V3 axis,normal;
    float radius,depth;
};
inline Palm anatomy(const CrossRig& r,int h){
    const int base=24+15*h;
    const auto root=[&](int digit){
        return r.reference[base+digit*3+(r.tip_index[h*4+digit-1]>=0)].position;
    };
    const auto span=root(1)-root(4);
    const auto mid=(root(1)+root(4))*.5f-r.reference[11+4*h].position;
    return {unit(mid),unit(pose::cross(mid,span))*(h?1.f:-1.f),length(mid)*.56f,length(span)*.235f};
}
inline float arm(const CrossRig& r,int h){
    const auto* p=r.reference.data()+9+h*4;
    return length(p[1].position-p[0].position)+length(p[2].position-p[1].position);
}
inline float spacing(const CrossRigs& rigs,const World& a,const World& b){
    const auto& l=rigs.source;
    const auto& r=rigs.target;
    return dot(l.reference[13].position,lateral(l))*a.scale.x-dot(r.reference[9].position,lateral(r))*b.scale.x+
        .586f*(std::min)(arm(l,1)*a.scale.x,arm(r,0)*b.scale.x)+4.f;
}

// Construct one contact in world axes relative to the player's double-precision origin.
inline bool plan(const CrossRigs& rigs,const World& a,const World& b,Frame& frame){
    const auto up=axes[2],right=rotate(a.rotation,lateral(rigs.source)),front=pose::cross(right,up);
    const V3 shift{float(b.x-a.x),float(b.y-a.y),float(b.z-a.z)};
    if(dot(right,rotate(b.rotation,lateral(rigs.target)))<.98f||std::abs(right.z)>.06f)return false;
    const auto shoulder=[&](const CrossRig& r,int j,const World& w){
        return rotate(w.rotation,product(w.scale,r.reference[j].position));
    };
    const auto l=shoulder(rigs.source,13,a),r=shift+shoulder(rigs.target,9,b);
    const float u=arm(rigs.source,1)*a.scale.x,v=arm(rigs.target,0)*b.scale.x;
    const float height=(std::max)(l.z-.783f*u,r.z-.783f*v);
    if(!(height<(std::min)(l.z,r.z)-.16f*(std::min)(u,v)))return false;
    const float t=frame.time,rel=frame.release;
    const float breathe=ease(t,1.45f,2.2f)*(1-ease(rel,0,.85f));
    const float slope=std::clamp((l.z-r.z)/(std::min)(u,v),-.55f,.55f);
    const auto normal=unit(front+right*(.04f+1.30f*slope)+up*.825f);
    const auto down=unit(normal*normal.z-up);
    const auto across=unit(pose::cross(normal,down));
    const float span=(std::min)(u,v);
    const float lift=1.8f*ease(t,.32f,.95f)*(1-ease(t,1.08f,1.85f));
    auto center=(l+r)*.5f;
    // One shared settling arc, with the receiving hand turning a beat later.
    const float settle=ease(t,1.32f,1.91f)*(1-ease(t,2.f,2.78f))*(1-ease(rel,0,.5f));
    const float walk=std::sin(t*1.56f)+.42f*std::sin(t*2.31f+.55f);
    center=center+front*(.283f*span+1.86f*breathe*walk+.88f*settle)
        +right*(.52f*breathe*std::sin(1.07f*t));
    center.z=height+lift+.48f*breathe*std::sin(1.91f*t)-.068f*span-.46f*settle;
    for(int i=0;i<2;++i){
        const auto& w=i?b:a;
        const auto& rig=i?rigs.target:rigs.source;
        const float scale=w.scale.x,sign=i?-1.f:1.f;
        if(!(scale>.01f&&std::abs(scale-w.scale.y)<.01f&&std::abs(scale-w.scale.z)<.01f))return false;
        const auto palm=anatomy(rig,1-i);
        if(!(palm.radius>1&&palm.depth>.3f&&length(palm.normal)>.99f))return false;
        const float raised=ease(height-(i?r:l).z,-.67f*(i?v:u),-.1f*(i?v:u));
        const auto dir=unit(down+across*(sign*(.49f+.68f*raised)));
        const float open=(std::max)(1-ease(t,.78f+i*.12f,1.36f),ease(rel,.29f,.79f));
        const auto wrist=center-normal*(sign*(scale*palm.depth+open*2.2f))
            -dir*(scale*palm.radius)-right*(sign*open*3.6f);
        if(length(wrist-(i?r:l))>(i?v:u)*.97f)return false;
        const auto inv=inverse(w.rotation);
        frame.side[i]={rotate(inv,wrist-(i?shift:V3{}))*(1/scale),rotate(inv,normal*sign),
            rotate(inv,dir),rotate(inv,up),rotate(inv,right),rotate(inv,front),palm.depth};
    }
    return true;
}

inline Q bind_local(const CrossRig& r,int j){
    return unit(inverse(r.reference[r.parent[j]].rotation)*r.reference[j].rotation);
}

// Keep the palm metacarpals rigid. Flex the three phalanges in their own
// anatomical planes, then bring each pad towards the shared contact surface.
inline void fingers(const CrossRig& r,Transform* data,CrossGripPose& cs,int h,const Target& goal,
                    float t,float release,float blend){
    const auto palm=anatomy(r,h);
    const int wrist=11+4*h;
    const auto delta=cs[wrist].rotation*inverse(r.reference[wrist].rotation);
    const auto normal=rotate(delta,palm.normal),direction=rotate(delta,palm.axis);
    const auto center=cs[wrist].position+direction*palm.radius+normal*goal.halfDepth;
    for(int d=0;d<5;++d){
        const int base=24+h*15+3*d;
        const int tip=d?r.tip_index[h*4+d-1]:-1;
        const int extra=tip>=0?1:0;
        const float delay=d?.028f*(4-d):.14f;
        const float curl=ease(t,1.36f+delay,1.78f+delay)*(1-ease(release,.015f*d,.26f+.015f*d));
        const auto ref=[&](int j)->const Transform&{
            return j==3?r.tip_reference[h*4+d-1]:r.reference[base+j];
        };
        const auto bone=[&](int j){return j==3?tip:r.index[base+j];};
        Q original[4];
        for(int j=0;j<3+extra;++j){
            auto& q=data[bone(j)].rotation;
            original[j]=q;
            q=j==3?unit(inverse(ref(2).rotation)*ref(3).rotation):bind_local(r,base+j);
            if(j<extra)continue;
            const int k=j-extra;
            const V3 ray=k<2?ref(j+1).position-ref(j).position:ref(j).position-ref(j-1).position;
            const auto hinge=unit(pose::cross(ray,palm.normal));
            const float amount=d?(k==0?3.f+d:k==1?9.f+2*d:6.f+d):(k==0?6.f:4.f);
            q=unit(q*axis_angle(rotate(inverse(ref(j).rotation),hinge),amount*curl));
        }
        grip_component_pose(r,data,cs);
        if(!d){
            // The two thumbs approach opposite sides of the web. Keep the
            // proximal segment on its own side before folding in the pad.
            const auto across=pose::cross(normal,direction)*(h?1.f:-1.f);
            for(int j=0;j<2;++j){
                const auto& joint=cs[base+j];
                auto end=cs[base+j+1].position;
                const float desired=-goal.halfDepth*(j?1.f:1.52f);
                auto target=end+normal*(desired-dot(end-center,normal));
                if(!h)target=target+across*(j?.68f:.45f);
                const auto swing=grip_arc(end-joint.position,target-joint.position,38.f);
                data[bone(j)].rotation=unit(inverse(cs[r.parent[base+j]].rotation)*swing*joint.rotation);
                grip_component_pose(r,data,cs);
            }
        }
        const auto pad=extra?grip_pad(cs[base+2],grip_compose(cs[base+2],data[tip])):
            grip_pad(cs[base+1],cs[base+2]);
        const float along=dot(pad-center,normal);
        // Tips beyond the opposite palm edge can curve around it.
        const float edge=dot(pad-center,direction);
        const float depth=d?(-.56f+1.6f*ease(edge,4.f,8.f)*curl):(-1.2f+.53f*curl);
        const float correction=std::clamp(depth-along,-3.35f,3.35f);
        grip_solve_digit(r,data,cs,h,d,pad+normal*correction,.42f+.58f*curl);
        for(int j=0;j<3+extra;++j){
            auto& q=data[bone(j)].rotation;
            q=slerp(original[j],q,blend);
        }
    }
}

inline bool solve(const CrossRig& r,Transform* data,const Frame& frame,int i){
    const int h=1-i,upper=9+4*h,elbow=upper+1,wrist=upper+2;
    const float sign=h?1.f:-1.f;
    const auto& g=frame.side[i];
    const float t=frame.time,rel=frame.release;
    const float reach=ease(t,.13f+.24f*i,1.12f+.18f*i)*(1-ease(rel,.39f+.06f*i,1.16f+.07f*i));
    const float turn=ease(t,.25f+.25f*i,1.24f+.10f*i)*(1-ease(rel,.34f,1.08f));
    const float body=ease(t,.04f+.14f*i,.79f+i*.10f)*(1-ease(rel,.52f,1.32f));
    if(body<=0&&reach<=0)return true;
    CrossGripPose cs;
    grip_component_pose(r,data,cs);
    // Floating idles can lift the pelvis by more than 20 cm. Settle the excess
    // height before contact, keeping ordinary idle motion and the feet intact.
    const auto rise=dot(cs[2].position-r.reference[2].position,g.up);
    if(rise>2.f){
        auto& hip=data[r.index[2]];
        const auto& root=cs[1];
        const auto drop=rotate(inverse(root.rotation),g.up)*((rise-2.f)*body);
        hip.position=hip.position-V3{drop.x/root.scale.x,drop.y/root.scale.y,drop.z/root.scale.z};
        cs[2]=grip_compose(root,hip);
    }
    // Unwind the idle's shoulder turn without changing the stance.
    const auto align=[&](int j,Q turn){
        auto& bone=data[r.index[j]];
        const auto& parent=cs[r.parent[j]];
        bone.rotation=slerp(bone.rotation,unit(inverse(parent.rotation)*turn*r.reference[j].rotation),body);
        cs[j]=grip_compose(parent,bone);
    };
    const auto turnIn=axis_angle(g.up,sign*(4.8f-2.2f*ease(t,1.25f,2.3f)));
    for(int j=3;j<=5;++j)align(j,turnIn);
    align(upper-1,turnIn*axis_angle(g.front,sign*2.5f));
    if(reach<=0)return true;
    grip_component_pose(r,data,cs);
    const auto shoulder=cs[upper].position;
    const float u=length(cs[elbow].position-shoulder),v=length(cs[wrist].position-cs[elbow].position);
    const auto axis=unit(g.wrist-shoulder);
    const float d=(std::min)(length(g.wrist-shoulder),(u+v)*.99f);
    if(!(d>std::abs(u-v)+.1f))return false;
    const auto target=shoulder+axis*d;
    const float raised=ease(dot(axis,g.up),-.72f,-.1f);
    const auto pole=g.front*(-1.f)-g.right*(sign*(.42f+.18f*raised))-g.up*.26f;
    const auto palm=anatomy(r,h);
    const auto hand=unit(cross_axes(g.direction,g.normal)*inverse(cross_axes(palm.axis,palm.normal))*r.reference[wrist].rotation);
    const auto neutral=rotate(hand*inverse(r.reference[wrist].rotation),
        unit(r.reference[wrist].position-r.reference[elbow].position));
    const auto preferred=axis*dot(neutral,axis)-neutral;
    const auto bend=unit(unit(pole-axis*dot(axis,pole))+preferred*(.42f+1.62f*raised));
    const float along=(u*u-v*v+d*d)/(2*d);
    const auto joint=shoulder+axis*along+bend*std::sqrt((std::max)(0.f,u*u-along*along));
    const auto swing=[&](int j,V3 dest){
        const auto ray=r.reference[j+1].position-r.reference[j].position;
        return unit(grip_arc(ray,dest,180.f)*r.reference[j].rotation);
    };
    auto armQ=swing(upper,joint-shoulder),foreQ=swing(elbow,target-joint);
    // Move pronation into the forearm, removing axial twist at the wrist.
    const auto twistQ=unit(hand*inverse(foreQ*bind_local(r,wrist)));
    const auto foreAxis=unit(target-joint);
    const auto proj=foreAxis*dot(V3{twistQ.x,twistQ.y,twistQ.z},foreAxis);
    const auto roll=unit(Q{proj.x,proj.y,proj.z,twistQ.w});
    foreQ=unit(roll*foreQ);
    const auto wristQ=unit(inverse(foreQ)*hand);
    if(std::abs((wristQ*inverse(bind_local(r,wrist))).w)<.755f)return false; // ~82 degrees
    const auto upperAxis=unit(joint-shoulder);
    const auto share=grip_arc(foreAxis,upperAxis,180.f);
    armQ=unit(slerp(Q{},share*roll*inverse(share),.36f)*armQ);
    auto blend=[&](int j,Q q,float weight){
        auto& local=data[r.index[j]].rotation;
        local=slerp(local,unit(q),weight);
    };
    blend(upper,inverse(cs[upper-1].rotation)*armQ,reach);
    blend(elbow,inverse(armQ)*foreQ,reach);
    blend(wrist,wristQ,turn);
    grip_component_pose(r,data,cs);
    if(reach>=1.f&&length(cs[wrist].position-g.wrist)>.15f)return false;
    fingers(r,data,cs,h,g,t,rel,turn);
    return true;
}
} // namespace handhold
