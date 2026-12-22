#pragma once

#include "WuWaLivePoseMath.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace wuwa_live_soft {
namespace pose = wuwa_live_pose;
using pose::Q;
using pose::Transform;
using pose::V3;

inline constexpr int max_points = 384;
enum class Kind : uint8_t { none, fringe, hair, skirt, ribbon, tail };

inline bool contains(std::string_view name, std::string_view part) { return name.find(part) != name.npos; }

inline bool protected_bone(std::string_view name) {
    constexpr std::string_view tokens[]{"finger","facial","eyeball","eyelid","eyebrow","eye_","mouth","lip_",
        "twist","camera","effect","attach","socket","weapon","prop","_ik","ik_","_root","root_"};
    if (name == "root" || name.starts_with("bip001") || name.starts_with("ik")) return true;
    return std::any_of(std::begin(tokens),std::end(tokens),[&](auto token){return contains(name,token);});
}

inline Kind classify(std::string_view name) {
    if (protected_bone(name)) return Kind::none;
    if (name.starts_with("bone_hair") || name.starts_with("hair") || name.starts_with("hiar_"))
        return contains(name,"liuhai") || contains(name,"daimao") || contains(name,"cebin") ||
            contains(name,"hair_f") || contains(name,"hairf_") || contains(name,"hiar_") ? Kind::fringe : Kind::hair;
    if (name.starts_with("bone_skirt") || name.starts_with("skirt_") ||
        name.starts_with("l_skirt_") || name.starts_with("r_skirt_")) return Kind::skirt;
    if (name.starts_with("bone_piao") || name.starts_with("piao_") || name.starts_with("ribbon_") ||
        name.starts_with("fadai_") || name.starts_with("bone_fadai")) return Kind::ribbon;
    if (name.starts_with("bone_tail")) return Kind::tail;
    return Kind::none;
}

inline bool valid(const Transform& t) {
    const float norm=pose::norm2(t.rotation);
    return norm>0.9f && norm<1.1f && pose::finite(t.position) && pose::finite(t.scale)
        && t.scale.x>0.001f && t.scale.y>0.001f && t.scale.z>0.001f;
}

inline V3 transform_point(const Transform& t,V3 p) {
    return t.position+pose::rotate(t.rotation,pose::product(t.scale,p));
}

inline Transform compose(const Transform& p,const Transform& l) {
    return {pose::unit(p.rotation*l.rotation),transform_point(p,l.position),0,pose::product(p.scale,l.scale),0};
}

struct Node {
    Transform ref{};
    V3 tip{};
    int parent{-1}, root{-1}, point{-1}, child{-1}, first_child{-1}, sibling{-1}, depth{};
    Kind kind{};
    bool needed{}, blocked{}, fork{};
};

struct PhysicsRig {
    uint64_t generation{};
    uintptr_t mesh{}, asset{};
    int count{}, points{}, candidates{}, skipped{};
    std::array<Node,pose::max_bones> nodes{};

    bool build(uint64_t id,uintptr_t component,uintptr_t skeletal_asset,int size,const int* parents,
        const Transform* refs,const char* names,size_t bytes,const int* mapped,size_t mapped_count,
        const int* tips,size_t tip_count,bool native_cloth) {
        generation=0;
        points=candidates=skipped=0;
        if (size<1 || size>pose::max_bones || !parents || !refs || !names || !bytes) return false;
        std::array<bool,pose::max_bones> protected_subtree{};
        std::array<bool,pose::max_bones> fixed{};
        for(size_t i=0;i<mapped_count;++i) if(mapped[i]>=0 && mapped[i]<size) fixed[mapped[i]]=true;
        for(size_t i=0;i<tip_count;++i) if(tips[i]>=0 && tips[i]<size) fixed[tips[i]]=true;
        const char* cursor=names;
        for(int i=0;i<size;++i) {
            const auto* end=static_cast<const char*>(std::memchr(cursor,0,bytes));
            if(!end || end==cursor || parents[i]>=i || (i==0 ? parents[i]!=-1 : parents[i]<0)) return false;
            const std::string_view name(cursor,static_cast<size_t>(end-cursor));
            bytes-=name.size()+1;
            cursor=end+1;
            auto& n=nodes[i];
            n=Node{};
            n.parent=parents[i];
            n.ref=refs[i];
            n.kind=fixed[i]?Kind::none:classify(name);
            protected_subtree[i]=fixed[i] || protected_bone(name);
        }
        if(bytes) return false;
        for(int i=size-1;i>0;--i) if(protected_subtree[i]) protected_subtree[nodes[i].parent]=true;
        for(int i=0;i<size;++i) {
            auto& n=nodes[i];
            if(n.kind==Kind::none) continue;
            ++candidates;
            // A zero-offset pivot or a shared prop anchor is fixed. Its independent
            // child strands can still move without changing the protected subtree.
            if(protected_subtree[i] || pose::length(n.ref.position)<0.01f) {
                n.kind=Kind::none;
                continue;
            }
            const auto* p=n.parent<0?nullptr:&nodes[n.parent];
            n.root=p && p->kind!=Kind::none?p->root:i;
            n.depth=n.root==i?0:p->depth+1;
            if(!valid(n.ref) ||
                (native_cloth && (n.kind==Kind::skirt || n.kind==Kind::ribbon)))
                nodes[n.root].blocked=true;
            if(p && p->kind!=Kind::none) {
                auto& parent=nodes[n.parent];
                n.sibling=parent.first_child;
                parent.first_child=i;
                parent.child=parent.child==-1?i:-2;
            }
        }
        // Hair forks share a real rotation. Use their longest continuation for the
        // particle, while keeping the shorter branches attached to the same joint.
        std::array<int,pose::max_bones> remaining{};
        for(int i=size-1;i>=0;--i) {
            auto& n=nodes[i];
            if(n.kind!=Kind::hair) continue;
            int selected=-1;
            bool mixed=false;
            for(int child=n.first_child;child>=0;child=nodes[child].sibling) {
                if(nodes[child].kind!=Kind::hair) { mixed=true; continue; }
                if(selected<0 || remaining[child]>=remaining[selected]) selected=child;
            }
            if(selected>=0) {
                remaining[i]=remaining[selected]+1;
                if(n.child==-2 && !mixed) {
                    n.child=selected;
                    n.fork=true;
                }
            }
        }
        for(int i=0;i<size;++i) {
            auto& n=nodes[i];
            if(n.root<0 || nodes[n.root].blocked || n.child==-2) continue;
            if(n.child>=0) n.tip=nodes[n.child].ref.position;
            else if(n.parent>=0 && nodes[n.parent].kind!=Kind::none) {
                const V3 along=pose::rotate(pose::inverse(pose::unit(n.ref.rotation)),pose::unit(n.ref.position));
                n.tip=along*std::clamp(pose::length(n.ref.position)*0.75f,0.5f,8.f);
            } else continue;
            if(!pose::finite(n.tip) || pose::length(n.tip)<0.01f) continue;
            if(points==max_points) return false;
            n.point=points++;
            for(int p=i;p>=0 && !nodes[p].needed;p=nodes[p].parent) nodes[p].needed=true;
        }
        count=size;
        skipped=candidates-points;
        generation=id;
        mesh=component;
        asset=skeletal_asset;
        return points>0;
    }
};

struct PhysicsFrame {
    uint64_t generation{}, serial{}, tick{};
    double x{}, y{}, z{};
    Q rotation{};
    V3 scale{1,1,1};
    float dt{};
    int lod{}, epoch{};
    bool native_cloth{};
};

struct Capsule { V3 a{}, b{}; float radius{}; };
struct Body {
    enum : size_t { pelvis, spine, chest, neck, head, left_shoulder, right_shoulder, left_arm, right_arm,
        left_elbow, right_elbow, left_thigh, right_thigh, left_knee, right_knee, left_foot, right_foot, left_hand, right_hand, count };
    std::array<int,count> index{};
    float height{};
    float shoulder{}, hip{};
};

struct Parameters { float angle, follow, inertia, gravity, freedom; };
inline Parameters parameters(Kind kind) {
    switch(kind) {
    case Kind::fringe: return {14.f,0.12f,0.30f,0.12f,0.f};
    case Kind::hair: return {32.f,0.035f,0.60f,0.42f,0.65f};
    case Kind::skirt: return {28.f,0.022f,0.64f,0.22f,0.85f};
    case Kind::tail: return {24.f,0.060f,0.50f,0.20f,0.40f};
    default: return {35.f,0.022f,0.65f,0.32f,0.52f};
    }
}

inline Q shortest_arc(V3 from,V3 to) {
    const float cosine=std::clamp(pose::dot(from,to),-1.f,1.f);
    if(cosine < -0.9999f) {
        const V3 side=std::abs(from.z)<0.9f?pose::axes[2]:pose::axes[0];
        const V3 axis=pose::unit(pose::cross(from,side));
        return {axis.x,axis.y,axis.z,0};
    }
    const V3 axis=pose::cross(from,to);
    return pose::unit(Q{axis.x,axis.y,axis.z,1.f+cosine});
}

inline V3 closest(V3 p,const Capsule& c) {
    const V3 axis=c.b-c.a;
    const float length=pose::dot(axis,axis);
    return c.a+axis*(length>1e-6f?std::clamp(pose::dot(p-c.a,axis)/length,0.f,1.f):0.f);
}

inline float clearance(V3 p,const Capsule& c) {
    return pose::length(p-closest(p,c))-c.radius;
}

inline V3 direction(V3 v,V3 fallback) {
    const auto result=pose::unit(v);
    return pose::dot(result,result)>0.5f?result:fallback;
}

inline V3 constrain(V3 base,V3 p,V3 rest,float length,float angle) {
    V3 line=direction(p-base,rest);
    const float cosine=pose::dot(line,rest);
    if(cosine<std::cos(angle*pose::radians)) {
        const auto arc=shortest_arc(rest,line);
        const float amount=angle*pose::radians/std::acos(std::clamp(cosine,-1.f,1.f));
        line=pose::rotate(pose::slerp(Q{},arc,amount),rest);
    }
    return base+line*length;
}

inline constexpr size_t capsule_count=16;
inline constexpr size_t first_leg_capsule=5, last_leg_capsule=8;

inline auto make_colliders(const Body& body,const Transform* fk) {
    const auto at=[&](size_t i){return fk[body.index[i]].position;};
    const auto limb=[&](size_t a,size_t b,float ratio,float cap){
        return Capsule{at(a),at(b),std::clamp(pose::length(at(a)-at(b))*ratio,body.height*0.022f,cap)};
    };
    const float trunk=std::clamp(body.shoulder*0.32f,body.height*0.063f,body.height*0.13f);
    const float pelvis_radius=std::clamp(body.hip*0.55f,body.height*0.06f,body.height*0.12f);
    const auto head=at(Body::head)+(at(Body::head)-at(Body::neck))*0.30f;
    return std::array<Capsule,capsule_count>{{
        {head,head,std::clamp(pose::length(at(Body::head)-at(Body::neck))*0.98f,body.height*0.047f,body.height*0.10f)},
        limb(Body::neck,Body::head,0.45f,trunk),{at(Body::chest),at(Body::neck),trunk},
        {at(Body::pelvis),at(Body::spine),pelvis_radius},{at(Body::pelvis),at(Body::pelvis),pelvis_radius},
        limb(Body::left_thigh,Body::left_knee,0.22f,pelvis_radius),
        limb(Body::right_thigh,Body::right_knee,0.22f,pelvis_radius),
        limb(Body::left_knee,Body::left_foot,0.15f,pelvis_radius),
        limb(Body::right_knee,Body::right_foot,0.15f,pelvis_radius),
        limb(Body::left_arm,Body::left_elbow,0.17f,trunk),
        limb(Body::right_arm,Body::right_elbow,0.17f,trunk),
        {at(Body::spine),at(Body::chest),trunk*0.92f},
        limb(Body::neck,Body::left_arm,0.37f,trunk),
        limb(Body::neck,Body::right_arm,0.37f,trunk),
        limb(Body::left_elbow,Body::left_hand,0.16f,trunk),
        limb(Body::right_elbow,Body::right_hand,0.16f,trunk)
    }};
}

inline bool free_strand(Kind kind) {
    return kind==Kind::hair || kind==Kind::fringe;
}

struct Counters {
    std::atomic<int> steps{}, consumed{}, contacts{}, fallbacks{}, resets{}, writes{}, planned{}, skipped{};
    int calibrated_pairs{}, leg_contacts{};
    std::atomic<int> residual_contacts{};
    std::atomic<int> reset_dt{}, reset_move{}, reset_rot{}, reset_epoch{};
    void reset() {
        steps=0; consumed=0; contacts=0; fallbacks=0; resets=0; writes=0; planned=0; skipped=0;
        calibrated_pairs=residual_contacts=leg_contacts=0;
        reset_dt=0; reset_move=0; reset_rot=0; reset_epoch=0;
    }
};

class PhysicsState {
    struct Point {
        V3 position{}, previous{}, anim_origin{}, origin{};
        Q target{}, swing{}, result{};
        bool seeded{}, solved{};
    };
    struct Calibration {
        std::array<float,capsule_count> radius{};
        float depth{};
    };
    std::array<Point,max_points> points_{};
    std::array<Calibration,max_points> calibration_{};
    std::array<int,pose::max_bones> chain_depth_{};
    std::array<Transform,pose::max_bones> fk_{}, anim_fk_{};
    std::array<Q,pose::max_bones> output_{};
    std::array<bool,pose::max_bones> rejected_{};
    std::array<bool,pose::max_bones> available_{};
    uint64_t calibrated_generation_{};
    PhysicsFrame previous_{};
    float accumulated_{};
    bool frozen_{};
    V3 last_anchor_{};

    bool calibrate(const PhysicsRig& rig,const Body& body,Counters& counters) {
        counters.calibrated_pairs=0;
        chain_depth_.fill(0);
        for(int i=0;i<rig.count;++i) {
            const auto& node=rig.nodes[i];
            available_[i]=valid(node.ref) && (node.parent<0 || available_[node.parent]);
            if(available_[i]) anim_fk_[i]=node.parent<0?node.ref:compose(anim_fk_[node.parent],node.ref);
            if(node.point>=0) chain_depth_[node.root]=std::max(chain_depth_[node.root],node.depth);
        }
        for(int index:body.index) if(index<0 || index>=rig.count || !available_[index]) return false;
        const auto shapes=make_colliders(body,anim_fk_.data());
        for(int i=0;i<rig.count;++i) {
            const auto& node=rig.nodes[i];
            if(node.point<0 || !available_[i]) continue;
            auto& c=calibration_[node.point];
            c={};
            c.depth=static_cast<float>(node.depth)/static_cast<float>(std::max(1,chain_depth_[node.root]));
            if(free_strand(node.kind)) continue;
            const auto tip=transform_point(anim_fk_[i],node.tip);
            for(size_t j=0;j<shapes.size();++j) {
                const float gap=pose::length(tip-closest(tip,shapes[j]));
                c.radius[j]=std::clamp(gap-body.height*0.002f,0.f,shapes[j].radius);
                if(c.radius[j]<shapes[j].radius) ++counters.calibrated_pairs;
            }
        }
        calibrated_generation_=rig.generation;
        return true;
    }

    // Cloth receives a small spring force. Never move the point directly onto
    // the surface: opposing contacts should cancel instead of taking turns.
    static V3 cloth_force(V3 tip,float length,Kind kind,const Calibration& c,
        const std::array<Capsule,capsule_count>& shapes,Counters& counters) {
        V3 force{};
        for(size_t j=0;j<shapes.size();++j) {
            const float radius=c.radius[j];
            if(radius<=0.f) continue;
            const V3 delta=tip-closest(tip,shapes[j]);
            const float d2=pose::dot(delta,delta);
            if(d2>=radius*radius) continue;
            const float distance=std::sqrt(d2);
            // Fade toward the axis where the outward normal changes sign.
            force=force+delta*((radius-distance)/std::max(distance,radius*0.45f));
            ++counters.contacts;
            if(radius-distance>0.25f) ++counters.residual_contacts;
            if(kind==Kind::skirt && j>=first_leg_capsule && j<=last_leg_capsule) ++counters.leg_contacts;
        }
        const float amount=kind==Kind::skirt?0.065f:0.035f;
        const float limit=length*(kind==Kind::skirt?0.022f:0.012f);
        return force*(amount*limit/std::sqrt(limit*limit+amount*amount*pose::dot(force,force)));
    }

public:
    bool prepare(const PhysicsRig& rig,const Body& body,Counters& counters) { return calibrate(rig,body,counters); }

    void reset() { previous_={}; accumulated_=0; frozen_=false; last_anchor_={}; calibrated_generation_=0; }

    // Only the private Fill copy is writable. Rotations are committed after checking the whole chain.
    int evaluate(const PhysicsRig& rig,const Body& body,const PhysicsFrame& frame,Transform* local,
        float weight,bool paused,Counters& counters) {
        const bool new_frame=frame.serial!=previous_.serial || frame.generation!=previous_.generation;
        const bool initialized=previous_.generation!=0;
        const bool usable_dt=std::isfinite(frame.dt) && frame.dt>0.f && frame.dt<=0.100f &&
            (!previous_.tick || (frame.tick>=previous_.tick && frame.tick-previous_.tick<=100));
        const double dx=previous_.x-frame.x,dy=previous_.y-frame.y,dz=previous_.z-frame.z;
        const auto rotation_delta=pose::unit(pose::inverse(frame.rotation)*previous_.rotation);
        const bool changed=initialized && (previous_.generation!=frame.generation || previous_.lod!=frame.lod || previous_.epoch!=frame.epoch ||
            previous_.native_cloth!=frame.native_cloth || (frozen_ && !paused));
        if(new_frame && frame.lod<0) {
            if(changed) {
                ++counters.resets;
                ++counters.reset_epoch;
            }
            previous_=frame;
            accumulated_=0;
            frozen_=paused;
            ++counters.consumed;
            counters.writes=0;
        }
        if(frame.lod<0 || !local || body.height<1.f) return 0;
        if(calibrated_generation_!=rig.generation && !calibrate(rig,body,counters)) return 0;
        rejected_.fill(false);
        for(int i=0;i<rig.count;++i) {
            const auto p=rig.nodes[i].parent;
            available_[i]=valid(local[i]) && (p<0 || available_[p]);
            if(!available_[i]) continue;
            // Use the target animation graph's auxiliary rotations on the retargeted body.
            // The reference pose is for calibration only. Never feed our own corrections back.
            anim_fk_[i]=p<0?local[i]:compose(anim_fk_[p],local[i]);
            fk_[i]=anim_fk_[i];
        }
        for(int index:body.index) if(index<0 || index>=rig.count || !available_[index]) return 0;
        const auto anchor=fk_[body.index[Body::pelvis]].position;
        const bool check_motion=initialized && !paused && previous_.lod>=0;
        const bool reset_dt=initialized && !paused && !usable_dt;
        const bool reset_move=check_motion && (dx*dx+dy*dy+dz*dz>body.height*body.height ||
            pose::length(anchor-last_anchor_)>body.height*0.4f);
        const bool reset_rot=check_motion && std::abs(rotation_delta.w)<0.8660254f;
        const bool discontinuity=changed || reset_dt || reset_move || reset_rot;
        const bool reset_frame=new_frame && (!initialized || discontinuity);
        const bool advance=new_frame && !paused && !reset_frame;
        int steps=0;
        constexpr float step=1.f/60.f;
        if(reset_frame) {
            accumulated_=0;
            for(auto& p:points_) p.seeded=p.solved=false;
            if(discontinuity) {
                ++counters.resets;
                if(reset_dt) ++counters.reset_dt;
                if(reset_move) ++counters.reset_move;
                if(reset_rot) ++counters.reset_rot;
                if(changed) ++counters.reset_epoch;
            }
        } else if(advance) {
            accumulated_+=frame.dt;
            steps=std::min(2,static_cast<int>((accumulated_+1e-6f)/step));
            accumulated_=std::clamp(accumulated_-step*static_cast<float>(steps),0.f,step);
        }
        const auto shapes=make_colliders(body,anim_fk_.data());
        // Smooth the added swing in the animated bone frame. The authored graph
        // and body motion remain current even between fixed integration steps.
        const float blend=advance ? 1.f-std::exp(-frame.dt*20.f) : 0.f;
        const float max_turn=frame.dt*212.f*pose::radians;
        const auto inverse_world=pose::inverse(frame.rotation);
        const V3 inverse_scale{1.f/frame.scale.x,1.f/frame.scale.y,1.f/frame.scale.z};
        const V3 translation=pose::product(inverse_scale,pose::rotate(inverse_world,
            {static_cast<float>(dx),static_cast<float>(dy),static_cast<float>(dz)}));
        const V3 gravity=pose::product(inverse_scale,pose::rotate(inverse_world,{0,0,-980.f}));
        const bool world_moved=dx!=0 || dy!=0 || dz!=0 || pose::rotated(rotation_delta);
        for(int i=0;i<rig.count;++i) {
            const auto& node=rig.nodes[i];
            if(!node.needed || !available_[i]) {
                if(node.point>=0 && !available_[i]) rejected_[node.root]=true;
                continue;
            }
            const auto* parent=node.parent<0?nullptr:&fk_[node.parent];
            if(node.point<0 || (frame.native_cloth && (node.kind==Kind::skirt || node.kind==Kind::ribbon))) {
                if (parent) fk_[i]=compose(*parent,local[i]);
                if(node.point>=0) rejected_[node.root]=true;
                continue;
            }
            auto actual=local[i];
            const auto incoming=parent?compose(*parent,actual):actual;
            const auto& anim=anim_fk_[i];
            const V3 origin=incoming.position;
            const V3 tip=node.child>=0?local[node.child].position:node.tip;
            const V3 scaled_tip=pose::product(incoming.scale,tip);
            const float length=pose::length(scaled_tip);
            if(!valid(anim) || !valid(incoming) || length<0.01f || !std::isfinite(length)) {
                rejected_[node.root]=true;
                continue;
            }
            const V3 anim_dir=pose::unit(pose::rotate(anim.rotation,scaled_tip));
            const V3 pose_tip=origin+anim_dir*length;
            auto& point=points_[node.point];
            const auto& calibration=calibration_[node.point];
            const auto param=parameters(node.kind);
            const float link_scale=std::clamp(length/12.f,0.15f,1.f);
            // A short segment is often one piece of a long strand. Avoid making
            // densely rigged hair and pleats progressively more rigid.
            const float freedom=param.freedom;
            const float follow=(param.follow+0.065f-0.045f*freedom)*(1.20f-0.44f*calibration.depth)
                /std::sqrt(link_scale+(1.f-link_scale)*freedom);
            const float damping=(node.kind==Kind::ribbon?0.665f:0.69f)+0.12f*link_scale+0.06f*calibration.depth;
            // Keep gravity from dominating short trim links.
            const float gravity_scale=std::sqrt(link_scale)*std::min(1.f,length/3.f);
            const float angle=param.angle*(0.48f+0.32f*calibration.depth+0.14f*freedom);
            if(!point.seeded) {
                point.position=point.previous=origin+pose::rotate(incoming.rotation,scaled_tip);
                point.anim_origin=anim.position;
                point.origin=origin;
                point.swing=point.target=Q{};
                point.seeded=true;
            }
            if(advance) {
                // Follow changes to the parent solver's offset without feeding them
                // back into Verlet. Keep some lag from the original animation itself.
                const float scale=free_strand(node.kind)?std::sqrt(link_scale):0.65f+0.35f*link_scale;
                const float anchor_lag=(0.34f+0.25f*freedom)*scale;
                const V3 transport=(origin-point.origin)-(anim.position-point.anim_origin)*anchor_lag;
                const auto inertia=[&](V3 position){
                    return world_moved?(translation+pose::rotate(rotation_delta,position)-position)*(param.inertia*scale):V3{};
                };
                point.position=point.position+inertia(point.position)+transport;
                point.previous=point.previous+inertia(point.previous)+transport;
                point.anim_origin=anim.position;
                point.origin=origin;
                for(int sub=0;sub<steps;++sub) {
                    V3 next=point.position+(point.position-point.previous)*damping+
                        (pose_tip-point.position)*follow+gravity*(step*step*param.gravity*gravity_scale*(0.46f+0.30f*freedom));
                    point.previous=point.position;
                    if(!pose::finite(next)) {
                        rejected_[node.root]=true;
                        break;
                    }
                    if(!free_strand(node.kind))
                        next=next+cloth_force(next,length,node.kind,calibration,shapes,counters);
                    point.position=constrain(origin,next,anim_dir,length,angle);
                }
                if(steps>0) {
                    const auto aim=direction(point.position-origin,anim_dir);
                    const auto swing=shortest_arc(anim_dir,aim);
                    point.target=pose::unit(pose::inverse(anim.rotation)*swing*anim.rotation);
                    point.solved=true;
                }
                if(point.solved) {
                    const Q delta=pose::inverse(point.swing)*point.target;
                    const float arc=2.f*std::acos(std::min(1.f,std::abs(delta.w)));
                    point.swing=pose::slerp(point.swing,point.target,arc*blend>max_turn?max_turn/arc:blend);
                    const Q rotation=anim.rotation*point.swing;
                    point.result=parent?pose::unit(pose::inverse(parent->rotation)*rotation):rotation;
                }
            }
            if(!point.solved) {
                fk_[i]=incoming;
                continue;
            }
            actual.rotation=pose::slerp(pose::unit(local[i].rotation),point.result,weight);
            fk_[i]=parent?compose(*parent,actual):actual;
            output_[i]=actual.rotation;
            const auto output_tip=transform_point(fk_[i],node.tip);
            if(!valid(fk_[i]) || !pose::finite(output_tip)) rejected_[node.root]=true;
        }
        int writes=0;
        for(int i=0;i<rig.count;++i) {
            const auto& node=rig.nodes[i];
            if(node.point<0) continue;
            if(rejected_[node.root]) {
                points_[node.point].seeded=points_[node.point].solved=false;
                ++counters.fallbacks;
                continue;
            }
            if(!points_[node.point].solved) continue;
            local[i].rotation=output_[i];
            ++writes;
        }
        if(new_frame) {
            previous_=frame;
            last_anchor_=anchor;
            frozen_=paused;
            counters.steps.fetch_add(steps);
            ++counters.consumed;
        }
        counters.writes.store(writes);
        return writes;
    }
};

} // namespace wuwa_live_soft
