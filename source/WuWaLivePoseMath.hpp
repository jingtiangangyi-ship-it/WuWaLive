#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

namespace wuwa_live_pose {

inline constexpr size_t joints = 22, fingers = 30, slots = joints + fingers;
inline constexpr int max_bones = 4096;
inline constexpr float radians = 0.01745329252f;
inline constexpr std::array<std::string_view, slots> names{
    "Bip001Pelvis", "Bip001Spine", "Bip001Spine1", "Bip001Spine2", "Bip001Neck", "Bip001Head",
    "Bip001LClavicle", "Bip001LUpperArm", "Bip001LForearm", "Bip001LHand",
    "Bip001RClavicle", "Bip001RUpperArm", "Bip001RForearm", "Bip001RHand",
    "Bip001LThigh", "Bip001LCalf", "Bip001LFoot", "Bip001LToe0",
    "Bip001RThigh", "Bip001RCalf", "Bip001RFoot", "Bip001RToe0",
    "Bip001LFinger0", "Bip001LFinger01", "Bip001LFinger02", "Bip001LFinger1", "Bip001LFinger11", "Bip001LFinger12",
    "Bip001LFinger2", "Bip001LFinger21", "Bip001LFinger22", "Bip001LFinger3", "Bip001LFinger31", "Bip001LFinger32",
    "Bip001LFinger4", "Bip001LFinger41", "Bip001LFinger42",
    "Bip001RFinger0", "Bip001RFinger01", "Bip001RFinger02", "Bip001RFinger1", "Bip001RFinger11", "Bip001RFinger12",
    "Bip001RFinger2", "Bip001RFinger21", "Bip001RFinger22", "Bip001RFinger3", "Bip001RFinger31", "Bip001RFinger32",
    "Bip001RFinger4", "Bip001RFinger41", "Bip001RFinger42"
};
inline constexpr std::array<int, joints> links{-1,0,1,2,3,4,3,6,7,8,3,10,11,12,0,14,15,16,0,18,19,20};
inline constexpr std::array<int, joints> pairs{-1,-1,-1,-1,-1,-1,10,11,12,13,6,7,8,9,18,19,20,21,14,15,16,17};

struct V2 { float x{}, y{}; };
struct V3 { float x{}, y{}, z{}; };
struct BoneChange { int index{}; V3 rotation{},shift{}; };
}
#include "WuWaLiveDetails.hpp"
#include "WuWaLiveShapes.hpp"
namespace wuwa_live_pose {
// 0 follows the motion, -1 explicitly overrides a channel with zero.
using FaceWeights=std::array<float,std::size(expressions)>;
struct BoneOffsets:std::array<V3,slots> {
    V3 pelvis{};
    V2 skirt{};
    int model{-1},used{};
    bool fabric=true;
    std::array<BoneChange,128> changes{};
    int find(int index)const{
        for(int i=0;i<used;++i)if(changes[i].index==index)return i;
        return -1;
    }
};
struct JointOffsets:BoneOffsets {
    FaceWeights face{};
    std::array<int,5> tongue{};
    bool expressive()const{return std::any_of(face.begin(),face.end(),[](float x){return x!=0;});}
};
inline bool adjusted(V3 v){return v.x!=0 || v.y!=0 || v.z!=0;}
inline bool has_offsets(const BoneOffsets& values){
    return values.skirt.x>0||values.skirt.y>0||adjusted(values.pelvis)||values.used||std::any_of(values.begin(),values.end(),adjusted);
}
struct Q { float x{}, y{}, z{}, w{1}; };
struct Transform { Q rotation; V3 position; uint32_t position_pad; V3 scale; uint32_t scale_pad; };
static_assert(sizeof(Transform)==48 && offsetof(Transform,position)==16 && offsetof(Transform,scale)==32);
inline constexpr std::array<V3, 3> axes{{{1,0,0},{0,1,0},{0,0,1}}};

inline V2 operator+(V2 a,V2 b) { return {a.x+b.x,a.y+b.y}; }
inline V2 operator-(V2 a,V2 b) { return {a.x-b.x,a.y-b.y}; }
inline V2 operator*(V2 a,float s) { return {a.x*s,a.y*s}; }
inline float dot(V2 a,V2 b) { return a.x*b.x+a.y*b.y; }
inline V3 operator+(V3 a,V3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
inline V3 operator-(V3 a,V3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline V3 operator*(V3 a,float s) { return {a.x*s,a.y*s,a.z*s}; }
inline V3 product(V3 a,V3 b) { return {a.x*b.x,a.y*b.y,a.z*b.z}; }
inline float dot(V3 a,V3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline V3 cross(V3 a,V3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
inline bool finite(V3 a) { return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z); }
inline float length(V3 a) { return std::sqrt(dot(a,a)); }
inline V3 unit(V3 a) { const float n=length(a); return n>1e-5f&&std::isfinite(n)?a*(1/n):V3{}; }
inline Q inverse(Q q) { return {-q.x,-q.y,-q.z,q.w}; }
inline Q operator*(Q a,Q b) {
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
        a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
inline float norm2(Q q) { return q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w; }
inline Q unit(Q q) {
    const float n=norm2(q);
    if (!(n>1e-8f) || !std::isfinite(n)) return {};
    const float s=1/std::sqrt(n);
    return {q.x*s,q.y*s,q.z*s,q.w*s};
}
inline bool rotated(Q q) { return std::abs(q.x)+std::abs(q.y)+std::abs(q.z)>1e-6f; }
inline V3 rotate(Q q,V3 p) {
    const V3 v{q.x,q.y,q.z}; const auto twice=cross(v,p)*2;
    return p+twice*q.w+cross(v,twice);
}
inline Q slerp(Q from, Q to, float weight) {
    float dot = from.x*to.x + from.y*to.y + from.z*to.z + from.w*to.w;
    if (dot < 0.f) {
        to = {-to.x,-to.y,-to.z,-to.w};
        dot = -dot;
    }
    float a = 1.f - weight, b = weight;
    if (dot < 0.9995f) {
        const float angle = std::acos(std::clamp(dot, 0.f, 1.f));
        const float denominator = std::sin(angle);
        a = std::sin(a*angle)/denominator;
        b = std::sin(b*angle)/denominator;
    }
    return unit(Q{a*from.x+b*to.x,a*from.y+b*to.y,a*from.z+b*to.z,a*from.w+b*to.w});
}

inline float smooth_weight(float time) {
    const float t = std::clamp(time, 0.f, 1.f);
    return t*t*(3.f-2.f*t);
}
inline Q axis_angle(V3 axis,float degrees) {
    const float a=degrees*radians*0.5f,s=std::sin(a);
    return unit(Q{axis.x*s,axis.y*s,axis.z*s,std::cos(a)});
}
// Opposing rolls can cancel in the palm while collapsing the skin at the elbow.
// Transfer only the common rotation about the upper-arm segment. Its tip and
// the entire component transform of the forearm remain unchanged.
inline void unwindArm(Q upperBind,Q foreBind,V3 upperAxis,V3 foreAxis,Q& upper,Q& fore){
    auto roll=[](Q q,V3 axis){
        return std::remainder(2.f*std::atan2(dot({q.x,q.y,q.z},axis),q.w)/radians,360.f);
    };
    const float a=roll(inverse(upperBind)*upper,upperAxis);
    const float b=roll(inverse(foreBind)*fore,foreAxis);
    if(a*b>=0)return;
    const float shared=std::min(std::abs(a),std::abs(b));
    const float fade=smooth_weight((shared-15.f)/35.f)*(1.f-smooth_weight((std::max(std::abs(a),std::abs(b))-145.f)/35.f));
    if(fade==0)return;
    const auto undo=axis_angle(upperAxis,-std::copysign(shared*.84f*fade,a));
    upper=unit(upper*undo);
    fore=unit(inverse(undo)*fore);
}
inline Q euler(V3 a) { return axis_angle(axes[2],a.z)*axis_angle(axes[1],a.y)*axis_angle(axes[0],a.x); }
inline V3 angles(Q q) {
    return {std::atan2(2*(q.w*q.x+q.y*q.z),1-2*(q.x*q.x+q.y*q.y))/radians,
        std::asin(std::clamp(2*(q.w*q.y-q.z*q.x),-1.f,1.f))/radians,
        std::atan2(2*(q.w*q.z+q.x*q.y),1-2*(q.y*q.y+q.z*q.z))/radians};
}
inline Q mirror(Q d,Q source,Q destination,V3 normal) {
    const auto common=source*d*inverse(source);
    const V3 axis{common.x,common.y,common.z};
    const V3 reflected=normal*(2*dot(normal,axis))-axis;
    return unit(inverse(destination)*Q{reflected.x,reflected.y,reflected.z,common.w}*destination);
}

struct Camera { V3 eye, pyr; float fov{}; };
inline bool valid(Camera c) { return finite(c.eye)&&finite(c.pyr)&&c.fov>1&&c.fov<179; }
struct View {
    V3 eye, forward, right, up;
    V2 center;
    float focal;
    View(Camera c,V2 extent) : eye(c.eye),center(extent*0.5f),focal(center.x/std::tan(c.fov*radians/2)) {
        const auto p=c.pyr.x*radians,y=c.pyr.y*radians,r=c.pyr.z*radians;
        const float cp=std::cos(p),sp=std::sin(p),cy=std::cos(y),sy=std::sin(y);
        forward={cp*cy,cp*sy,sp};
        const V3 level_right{-sy,cy,0}, level_up{-sp*cy,-sp*sy,cp};
        right=level_right*std::cos(r)-level_up*std::sin(r);
        up=level_right*std::sin(r)+level_up*std::cos(r);
    }
    float depth(V3 p) const { return dot(p-eye,forward); }
    bool project(V3 p,V2& screen) const {
        const auto d=p-eye;
        const float z=dot(d,forward);
        if (!(z>1.f)) return false;
        screen={center.x+dot(d,right)*focal/z,center.y-dot(d,up)*focal/z};
        return std::isfinite(screen.x)&&std::isfinite(screen.y);
    }
    float handle_size(V3 p) const { return 65.f*depth(p)/focal; }
};

struct SegmentHit { float distance2, fraction; };
inline SegmentHit segment_hit(V2 p,V2 a,V2 b) {
    const auto d=b-a; const float n=dot(d,d);
    const float t=n>0.01f?std::clamp(dot(p-a,d)/n,0.f,1.f):0;
    const auto gap=p-(a+d*t);
    return {dot(gap,gap),t};
}
inline float drag_along(V2 movement,V2 screen_direction) {
    const float n=dot(screen_direction,screen_direction);
    return n>0.01f?dot(movement,screen_direction)/n:0;
}

struct Ring {
    V3 origin, a, b;
    V3 point(float degrees) const {
        const float angle=degrees*radians;
        return origin+a*std::cos(angle)+b*std::sin(angle);
    }
    float drag(const View& view,float angle,V2 movement) const {
        V2 from,to;
        if (!view.project(point(angle-0.5f),from)||!view.project(point(angle+0.5f),to)) return 0;
        return std::clamp(drag_along(movement,to-from),-45.f,45.f);
    }
};

struct RingHit { float distance2{std::numeric_limits<float>::infinity()},angle{}; };
inline constexpr int ring_edges=64;
inline RingHit ring_hit(const View& view,const Ring& ring,V2 mouse) {
    RingHit best;
    constexpr float step=360.f/ring_edges;
    V2 a;
    bool a_valid=view.project(ring.point(0),a);
    for (int i=1;i<=ring_edges;++i) {
        V2 b;
        const bool b_valid=view.project(ring.point(static_cast<float>(i)*step),b);
        if (a_valid&&b_valid) {
            const auto hit=segment_hit(mouse,a,b);
            if (hit.distance2<best.distance2) best={hit.distance2,(static_cast<float>(i-1)+hit.fraction)*step};
        }
        a=b; a_valid=b_valid;
    }
    return best;
}

enum class Hand : int32_t { base, relaxed, open, fist, victory, point, count };
struct Edit { std::array<Q,joints> rotation{}; V3 pelvis{}; std::array<Hand,2> hands{}; };

class History {
    std::array<Edit,64> entries_{};
    size_t next_{},size_{};
public:
    void clear() { next_=size_=0; }
    bool available() const { return size_!=0; }
    void push(const Edit& edit) {
        entries_[next_]=edit;
        next_=(next_+1)%entries_.size();
        size_=(std::min)(size_+1,entries_.size());
    }
    bool pop(Edit& edit) {
        if (!size_) return false;
        --size_;
        next_=(next_+entries_.size()-1)%entries_.size();
        edit=entries_[next_];
        return true;
    }
};

} // namespace wuwa_live_pose

#include "WuWaLiveSkirtFit.hpp"
namespace wuwa_live_pose {
inline bool skirt_supported(int model){
    return model>=0&&model<int(std::size(detail_rigs))&&skirt_ranges[model]!=skirt_ranges[model+1];
}
inline void apply_skirt(Transform* local,const BoneOffsets& edits){
    const auto amount=edits.skirt;
    if(amount.x<=0&&amount.y<=0)return;
    for(int k=skirt_ranges[edits.model];k<skirt_ranges[edits.model+1];++k){
        const auto& t=skirt_targets[k];
        const float weight=amount.x*t.left+amount.y*(1-t.left);
        if(weight<=0)continue;
        auto& bone=local[t.index];
        const auto q=bone.rotation,r=t.target;
        const float a=1-weight,b=(q.x*r.x+q.y*r.y+q.z*r.z+q.w*r.w)<0?-weight:weight;
        bone.rotation=unit(Q{a*q.x+b*r.x,a*q.y+b*r.y,a*q.z+b*r.z,a*q.w+b*r.w});
        bone.position=bone.position+t.shift*weight;
    }
}
}

#include "WuWaLiveFabricData.hpp"
#include "WuWaLivePanelFit.hpp"
namespace wuwa_live_pose {
inline bool fabric_supported(int model){
    return model>=0&&model<int(std::size(detail_rigs))&&fabric_ranges[model]<fabric_ranges[model+1];
}
struct FabricMotion {
    Q hairFollow{};
    int session{},model{-1};
    uint64_t tick{};
    V3 contact[512]{},drape[512]{},drapeSpeed[512]{};
    float arc[512]{},rate[512]{};
    V3 reference[512]{},offset[512]{},velocity[512]{},transport[512]{};
};
struct FabricPoint {
    V3 reference,step,start,lambda;
    Q bend;
    float rest,width,stretchLambda,widthLambda,alpha;
};
inline void fabric_distance(V3& a,V3& b,float rest,float alpha,float& lambda,bool movable){
    const auto edge=b-a;
    const float distance=length(edge);
    if(distance<.0001f)return;
    const float change=(rest-distance-alpha*lambda)/((movable?2.f:1.f)+alpha);
    const auto delta=edge*(change/distance);
    lambda+=change;
    if(movable)a=a-delta;
    b=b+delta;
}
struct ClothColumn {
    V3 bend,edge,point[2],pull;
    float weight,support;
};
inline Q cloth_turn(V3 rotation){
    const float angle=length(rotation);
    return angle>.00001f?axis_angle(rotation*(1.f/angle),angle/radians):Q{};
}
// Each strip has a pinned waist and two virtual rows. Shared skin weights
// identify seams. Tension can carry a free strip but cannot undo leg support.
inline void cloth_grid(int model,const V3* position,ClothColumn* grid){
    const int first=panel_ranges[model],end=panel_ranges[model+1];
    for(int iteration=0;iteration<3;++iteration){
        for(int i=first;i<end;++i){
            const int r=skirt_panels[i].hinge;
            auto& column=grid[r];
            const auto edge=rotate(cloth_turn(column.bend),column.edge);
            column.point[0]=position[r]+edge*.5f;
            column.point[1]=position[r]+edge;
            column.pull={};
            column.weight=0;
        }
        for(int i=seam_ranges[model];i<seam_ranges[model+1];++i){
            const auto& seam=cloth_seams[i];
            for(int row=0;row<2;++row){
                const float fraction=row==0?.5f:1.f;
                const auto rest=position[seam.a]-position[seam.b]+(grid[seam.a].edge-grid[seam.b].edge)*fraction;
                const auto span=grid[seam.a].point[row]-grid[seam.b].point[row];
                const float width=length(span);
                const float stretch=width-length(rest)*1.06f;
                if(stretch<=0)continue;
                auto tension=[&](int r,int other){
                    auto& free=grid[r];
                    const auto& held=grid[other];
                    const float load=smooth_weight((length(held.bend)-length(free.bend))/.5f);
                    if(load<=0)return;
                    const auto arm=free.point[row]-position[r];
                    const auto shift=(held.point[row]-free.point[row])*(stretch/width);
                    const auto turn=cross(arm,shift)*(1.f/std::max(dot(arm,arm),1.f));
                    const auto delta=held.bend-free.bend;
                    const float amount=std::clamp(dot(turn,delta)/dot(delta,delta),0.f,.38f);
                    free.pull=free.pull+delta*(amount*seam.strength*load);
                    free.weight+=load;
                };
                tension(seam.a,seam.b);
                tension(seam.b,seam.a);
            }
        }
        for(int i=first;i<end;++i){
            auto& column=grid[skirt_panels[i].hinge];
            column.bend=column.bend+column.pull*(.47f*column.support/std::max(1.f,column.weight));
        }
    }
}
// Contact is relative to the authored clearance. Sample shafts as well as tips.
// Keep the correction separate from XPBD velocity and from the incoming pose.
inline void hair_contact(Transform* local,const Transform* world,int model,const short* parents,
                         FabricMotion& state,bool reset,float elapsed){
    const int first=hair_ranges[model],end=hair_ranges[model+1];
    if(first==end)return;
    const auto& joint=detail_rigs[model].mapped;
    struct Capsule {V3 origin,axis; float inverseLength,radius;};
    Capsule body[std::size(hair_bodies)];
    const float size=length(world[joint[15]].position-world[joint[14]].position);
    for(size_t i=0;i<std::size(body);++i){
        const auto& spec=hair_bodies[i];
        const auto start=world[joint[spec.start]].position;
        const auto axis=world[joint[spec.end]].position-start;
        body[i]={start,axis,1.f/std::max(.001f,dot(axis,axis)),spec.radius*size};
    }
    // Reconstruct the submitted skirt pose before solving the outer hair layer.
    // The original world array is the uncorrected animation.
    static thread_local V3 layer[512];
    if(model==76){
        for(int strip=panel_ranges[model];strip<panel_ranges[model+1];++strip){
            const auto& panel=skirt_panels[strip];
            int chain[512],count=0;
            for(int k=panel.tip;k!=panel.hinge;k=parents[k])chain[count++]=k;
            layer[panel.hinge]=world[panel.hinge].position;
            Q basis=world[parents[panel.hinge]].rotation;
            while(count){
                const int k=chain[--count],p=parents[k];
                basis=basis*local[p].rotation;
                layer[k]=layer[p]+rotate(basis,product(world[p].scale,local[k].position));
            }
        }
    }
    // Walk in skeleton order, so forks inherit the corrected parent transform.
    static thread_local V3 center[512];
    static thread_local Q orientation[512];
    center[0]=world[0].position;
    orientation[0]=world[0].rotation;
    int next=1;
    const float blend=1.f-std::exp(-elapsed*50.f);
    for(int i=first;i<end;++i){
        const auto& link=hair_links[i];
        const int r=link.pivot;
        for(;next<=r;++next){
            const int p=parents[next];
            center[next]=center[p]+rotate(orientation[p],product(world[p].scale,local[next].position));
            orientation[next]=orientation[p]*local[next].rotation;
        }
        const auto edge=rotate(orientation[r],product(world[r].scale,local[link.tip].position));
        const float squared=dot(edge,edge);
        V3 correction{};
        float weight=0;
        const auto back=rotate(world[joint[3]].rotation,link.back);
        const auto* clearance=link.clearance;
        for(float t:{.4f,.72f,1.f}){
            const auto point=center[r]+edge*t;
            for(const auto& capsule:body){
                const float radius=capsule.radius*float(*clearance++)/255.f;
                const auto diff=point-capsule.origin;
                const auto normal=diff-capsule.axis*std::clamp(dot(diff,capsule.axis)*capsule.inverseLength,0.f,1.f);
                const float d2=dot(normal,normal);
                if(d2>=radius*radius)continue;
                const float distance=std::sqrt(d2);
                const float depth=radius-distance;
                const float influence=smooth_weight(depth/1.5f);
                const auto radial=normal*(1.f/std::max(distance,.55f));
                // Back hair should not take a shortcut across the chest.
                const auto biased=radial+back*(1.25f-dot(back,radial));
                const auto direction=biased*(1.f/std::max(.6f,length(biased)));
                correction=correction+cross(edge,direction)*(influence*depth/std::max(6.f,squared*t));
                weight+=influence;
            }
        }
        if(model==76 && dot(link.back,link.back)>.25f){
            const auto tip=center[r]+edge;
            const float spacing=size*.21f;
            for(int strip=panel_ranges[model];strip<panel_ranges[model+1];++strip){
                const auto& panel=skirt_panels[strip];
                if(panel.knee<0)continue;
                for(int k=panel.tip;k!=panel.hinge;k=parents[k]){
                    const auto start=layer[parents[k]];
                    const auto span=layer[k]-start;
                    const auto offset=tip-start;
                    const auto normal=offset-span*std::clamp(dot(offset,span)/std::max(.001f,dot(span,span)),0.f,1.f);
                    const float distance=length(normal);
                    if(distance>=spacing)continue;
                    const auto radial=normal*(1.f/std::max(.5f,distance));
                    const auto direction=unit(radial+back*(1.2f-dot(radial,back)));
                    const float depth=spacing-distance;
                    const float influence=smooth_weight(depth/1.5f);
                    correction=correction+cross(edge,direction)*(influence*depth/std::max(6.f,squared));
                    weight+=influence;
                }
            }
        }
        correction=correction*(1.f/std::max(1.f,weight));
        correction=correction*(.36f/std::max(.36f,length(correction)));
        auto& angle=state.contact[r];
        if(reset)angle=correction;
        else{
            const auto change=correction-angle;
            angle=angle+change*std::min(blend,elapsed*link.rate/std::max(.0001f,length(change)));
        }
        if(dot(angle,angle)<1.e-10f)continue;
        orientation[r]=unit(cloth_turn(angle)*orientation[r]);
        local[r].rotation=unit(inverse(orientation[parents[r]])*orientation[r]);
    }
}
inline void simulate_fabric(Transform* local,int model,FabricMotion* history=nullptr,int session=0,uint64_t tick=0,float gain=1.f){
    if(!fabric_supported(model))return;
    const int first=fabric_ranges[model],end=fabric_ranges[model+1];
    const auto* parents=fabric_parents+fabric_starts[model];
    const int count=detail_rigs[model].count;
    static thread_local Transform world[512];
    static thread_local FabricPoint points[512];
    static thread_local V3 position[512];
    static thread_local Q swing[512];
    world[0]=local[0];
    for(int i=1;i<count;++i){
        const auto& parent=world[parents[i]];
        auto& w=world[i];
        w.position=parent.position+rotate(parent.rotation,product(parent.scale,local[i].position));
        w.rotation=parent.rotation*local[i].rotation;
        w.scale=product(parent.scale,local[i].scale);
    }
    const int hip=detail_rigs[model].mapped[0];
    const V3 gravity{0,0,-1};

    static thread_local V3 target[512];
    static thread_local FabricMotion preview;
    auto& state=history?*history:preview;
    const bool reset=!history||state.model!=model||state.session!=session||tick<state.tick||
        tick-state.tick>=100||length(world[hip].position-state.reference[hip])>100.f;
    const float elapsed=reset?0.f:float(tick-state.tick)*.001f;
    const int steps=reset?0:int(std::ceil(elapsed*120.f));
    const float dt=steps?elapsed/steps:0.f;
    const float invDt2=dt>0?1.f/(dt*dt):0.f;
    // Give long hair a slower return than the pinned roots or garment panels.
    bool hair[512]{};
    Q hairLag{};
    if(model==76){
        const Q head=world[detail_rigs[model].mapped[5]].rotation;
        state.hairFollow=reset?head:slerp(state.hairFollow,head,1.f-std::exp(-elapsed*7.f));
        hairLag=unit(state.hairFollow*inverse(head));
        const float angle=2.f*std::acos(std::clamp(std::abs(hairLag.w),0.f,1.f));
        if(angle>.46f)hairLag=slerp(Q{},hairLag,.46f/angle);
        for(int i=hair_ranges[model];i<hair_ranges[model+1];++i)
            hair[hair_links[i].tip]=true;
    }
    for(int i=first;i<end;++i){
        const auto& n=fabric_nodes[i];
        const int k=n.tip;
        auto& p=points[k];
        // Gravity projected onto the chain's hinge plane. The panel's
        // natural flare breaks symmetry at the unstable upside-down pole.
        const auto anchorRotation=world[n.anchor].rotation;
        const auto down=unit(rotate(anchorRotation,n.down));
        const float vertical=std::clamp(dot(down,gravity),-1.f,1.f);
        const auto outward=rotate(anchorRotation,n.outward);
        const float radial=dot(gravity,outward);
        const float flare=.24f*(1.f-vertical);
        const float load=std::max(0.f,radial)+flare;
        const float equilibrium=std::atan2(load,vertical+.18f)*n.flex;
        auto& arc=state.arc[k];
        auto& rate=state.rate[k];
        if(reset){arc=equilibrium;rate=0;}
        const float frequency=24.f-std::min(n.depth*.09f,7.f);
        for(int t=0;t<steps;++t){
            rate+=((equilibrium-arc)*frequency*frequency-1.58f*frequency*rate)*dt;
            arc+=rate*dt;
        }
        p.bend=axis_angle(cross(down,outward),arc/radians);
        if(!n.mobile)target[n.pivot]=world[n.pivot].position;
        const auto edge=world[k].position-world[n.pivot].position;
        target[k]=target[n.pivot]+rotate(p.bend,edge);
        if(reset){
            state.reference[k]=target[k];
            state.velocity[k]=state.transport[k]=state.offset[k]={};
        }
        p.reference=state.reference[k];
        const auto travel=target[k]-p.reference;
        p.step=steps?travel*(1.f/steps):V3{};
        if(elapsed>0){
            const auto speed=travel*(1.f/elapsed);
            const auto impulse=state.transport[k]-speed;
            const float magnitude=length(impulse);
            state.velocity[k]=state.velocity[k]+impulse*(gain*(model>=74?.82f:.13f)*std::min(1.f,260.f/std::max(magnitude,1.f)));
            state.transport[k]=speed;
        }
        if(!n.mobile){
            auto& anchor=points[n.pivot];
            anchor.reference=reset?world[n.pivot].position:state.reference[n.pivot];
            anchor.step=steps?(world[n.pivot].position-anchor.reference)*(1.f/steps):V3{};
            state.reference[n.pivot]=world[n.pivot].position;
        }
        p.rest=length(world[k].position-world[n.pivot].position);
        if(n.neighbor>=0)p.width=length(target[k]-target[n.neighbor]);
        const float compliance=hair[k]?.0048f*(1.f+smooth_weight(n.depth/42.f)):(model>=74?.0048f:.00032f);
        p.alpha=invDt2*compliance*std::clamp(n.depth/9.f,.25f,6.f);
        state.reference[k]=target[k];
    }
    const float drag=std::exp(-dt*(model>=74?6.f:18.f));
    for(int step=0;step<steps;++step){
        for(int i=first;i<end;++i){
            const auto& n=fabric_nodes[i];
            const int k=n.tip;
            auto& p=points[k];
            if(!n.mobile){
                auto& anchor=points[n.pivot];
                anchor.reference=anchor.reference+anchor.step;
                position[n.pivot]=anchor.reference;
            }
            p.reference=p.reference+p.step;
            p.start=state.offset[k];
            position[k]=p.reference+p.start+state.velocity[k]*(drag*dt);
            p.lambda={};p.stretchLambda=p.widthLambda=0;
        }
        for(int iteration=0;iteration<4;++iteration){
            for(int i=first;i<end;++i){
                const auto& n=fabric_nodes[i];
                const int k=n.tip;
                auto& p=points[k];
                // Compliant attachment to the incoming shape, then XPBD panel and length constraints.
                const auto change=(p.reference-position[k]-p.lambda*p.alpha)*(1.f/(1.f+p.alpha));
                p.lambda=p.lambda+change;
                position[k]=position[k]+change;
                if(n.neighbor>=0)fabric_distance(position[n.neighbor],position[k],p.width,.00002f*invDt2,p.widthLambda,true);
                fabric_distance(position[n.pivot],position[k],p.rest,.000001f*invDt2,p.stretchLambda,n.mobile);
            }
        }
        for(int i=first;i<end;++i){
            const int k=fabric_nodes[i].tip;
            const auto& p=points[k];
            state.offset[k]=position[k]-p.reference;
            if(model>=74){
                const float limit=std::min(12.f,.32f*fabric_nodes[i].depth);
                const float magnitude=length(state.offset[k]);
                if(magnitude>limit)state.offset[k]=state.offset[k]*(limit/magnitude);
            }
            state.velocity[k]=(state.offset[k]-p.start)*(1.f/dt);
        }
    }
    // Write rotations only. Retain bone lengths, scales, and the original twist.
    for(int i=first;i<end;++i){
        const auto& n=fabric_nodes[i];
        const int r=n.pivot,k=n.tip;
        const auto edge=world[k].position-world[r].position;
        const auto bent=rotate(points[k].bend,edge);
        const auto a=unit(bent);
        const auto b=unit(bent+state.offset[k]-(n.mobile?state.offset[r]:V3{}));
        const auto axis=cross(a,b);
        // Very short links turn tiny solver residuals into visible jitter.
        const float softness=std::max(.25f,5.f/std::max(1.f,points[k].rest));
        auto delta=unit(Q{axis.x,axis.y,axis.z,1.f+dot(a,b)+softness})*points[k].bend;
        if(model>=74){
            const float angle=2.f*std::acos(std::clamp(std::abs(delta.w),0.f,1.f));
            if(angle>.46f)delta=slerp(Q{},delta,.46f/angle);
        }
        // Counter-rotate progressively along a strand. The parent swing is
        // removed below so this delay does not accumulate once per joint.
        if(hair[k]){
            const float weight=smooth_weight(n.depth/34.f);
            delta=unit(slerp(Q{},hairLag,weight)*delta);
        }
        const auto parent=n.mobile?swing[r]:Q{};
        swing[k]=delta;
        if(!n.mobile){position[r]=world[r].position;swing[r]={};}
        position[k]=position[r]+rotate(delta,edge);
        const auto basis=world[parents[r]].rotation;
        local[r].rotation=unit(inverse(basis)*inverse(parent)*delta*world[r].rotation);
    }
    // Stay on the original side of the thigh even when a pose is set in one frame.
    // A single hinge carries the strip. Do not feed contact back into inertia.
    static thread_local ClothColumn grid[512];
    const auto& jointsMap=detail_rigs[model].mapped;
    for(int i=panel_ranges[model];i<panel_ranges[model+1];++i){
        const auto& panel=skirt_panels[i];
        const int r=panel.hinge;
        const auto down=unit(rotate(world[hip].rotation,panel.down));
        const auto edge=position[panel.probe]-position[r];
        V3 demand{};
        float total=0;
        grid[r].support=0;
        for(int joint:{14,18}){
            const auto origin=world[jointsMap[joint]].position;
            const auto thigh=world[jointsMap[joint+1]].position-origin;
            const float radius=length(thigh)*.20f;
            const float vertical=dot(thigh,down);
            const auto reach=thigh-down*vertical;
            const float span=length(reach);
            if(span<=radius*.7f)continue;
            const auto forward=reach*(1.f/span);
            const auto axis=cross(down,forward);
            const auto base=position[r]-origin;
            const auto sample=base+edge*.64f;
            const float distance=dot(sample,forward);
            const float lateral=std::abs(dot(sample,axis));
            // The centre back strip spans both legs. Include its shared edge in the support area.
            const float halfWidth=model==76 ? .55f : 0.f;
            const float overlap=smooth_weight((1.95f+halfWidth-lateral/radius)/.8f)*
                smooth_weight((distance/radius+skirt_fit[model].aperture)/(.47f-.15f*smooth_weight(panel.reach-1.f)))*smooth_weight((span-distance+radius)/radius);
            if(overlap<=0)continue;
            const float height=dot(edge,down),width=dot(edge,forward);
            if(height<=0)continue;
            const float angle=std::min(std::atan2(span,vertical),105.f*radians);
            const float clearance=skirt_fit[model].margin*radius-std::cos(angle)*dot(base,forward)+std::sin(angle)*dot(base,down);
            const float limit=angle+std::asin(std::clamp(clearance/std::hypot(height,width),-.65f,.65f));
            const float bend=std::clamp(limit-std::atan2(width,height),0.f,95.f*radians);
            const float weight=overlap*smooth_weight((span/radius-.7f)/1.2f)*smooth_weight(height*panel.reach/radius);
            grid[r].support=std::max(grid[r].support,smooth_weight((distance/radius+.22f)/.4f)*smooth_weight(bend/.22f));
            demand=demand+axis*(weight*bend);
            total+=weight*smooth_weight(bend/(10.f*radians));
        }
        demand=demand*(1.f/std::max(1.f,total));
        grid[r].bend=demand;
        grid[r].edge=edge*panel.reach;
    }
    if(seam_ranges[model]!=seam_ranges[model+1])cloth_grid(model,position,grid);
    for(int i=panel_ranges[model];i<panel_ranges[model+1];++i){
        const auto& panel=skirt_panels[i];
        const int r=panel.hinge;
        const auto demand=grid[r].bend;
        auto& rotation=state.contact[r];
        if(reset)rotation=demand;
        else{
            const auto change=demand-rotation;
            const float blend=1.f-std::exp(-elapsed*65.f);
            rotation=rotation+change*std::min(blend,elapsed*18.f/std::max(length(change),.0001f));
        }
        auto bendStrip=[&](int index,V3 amount){
            if(dot(amount,amount)<1.e-10f)return;
            const auto basis=swing[index]*world[parents[index]].rotation;
            local[index].rotation=unit(inverse(basis)*cloth_turn(amount)*basis*local[index].rotation);
        };
        bendStrip(r,rotation);
        if(panel.knee<0)continue;
        // Store angular lag in pelvic coordinates. The unsupported end is
        // slower than the thigh and keeps moving briefly after release.
        const auto pelvis=world[hip].rotation;
        const float hang=smooth_weight(dot(rotate(pelvis,panel.down),gravity));
        const float tail=length(position[panel.tip]-position[panel.knee]);
        const float frequency=30.f-std::min(12.f,tail*.28f);
        const auto targetDrape=rotate(inverse(pelvis),rotation)*hang;
        auto& drape=state.drape[r];
        auto& speed=state.drapeSpeed[r];
        if(reset){drape=targetDrape;speed={};}
        for(int step=0;step<steps;++step){
            speed=speed+((targetDrape-drape)*(frequency*frequency)-speed*(1.5f*frequency))*dt;
            drape=drape+speed*dt;
        }
        const auto lag=rotate(pelvis,targetDrape-drape);
        const auto follow=rotation*hang+lag*(.42f/std::max(1.f,length(lag)*2.f));
        bendStrip(panel.knee,follow*(-.44f));
        if(panel.hem>=0)bendStrip(panel.hem,follow*(-.42f));
    }
    hair_contact(local,world,model,parents,state,reset,elapsed);
    state.reference[hip]=world[hip].position;
    state.model=model;state.session=session;state.tick=tick;
}
}
