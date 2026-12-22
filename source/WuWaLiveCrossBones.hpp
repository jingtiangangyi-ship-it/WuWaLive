#pragma once
#include <memory>
#include "WuWaLiveCrossSoftPhysics.hpp"

// Included after the native Fill ABI and the bounded atomic publication type.
namespace wuwa_live_native_bones {

inline constexpr size_t cross_bones = pose::slots + 2;
inline constexpr size_t cross_pelvis = 2;
inline constexpr size_t cross_first_finger = cross_bones - pose::fingers;
inline constexpr size_t cross_tips = 8;
inline constexpr uint64_t cross_stale_ms = 300;
inline constexpr uint64_t cross_enter_ms = 180;
inline constexpr uint64_t cross_exit_ms = 150;
inline constexpr uint64_t cross_switch_ms = 420;
inline constexpr uint64_t cross_load_grace_ms = 260;
inline constexpr uint64_t cross_join_ms = 600;

struct CrossRig {
    uintptr_t mesh{}, asset{};
    int count{};
    int mapped_count{};
    std::array<int, cross_bones> index{}, parent{};
    std::array<pose::Transform, cross_bones> reference{};

    std::array<int, cross_tips> tip_index{-1,-1,-1,-1,-1,-1,-1,-1};
    std::array<pose::Transform, cross_tips> tip_reference{};

    int upper_neck{-1};

    bool matches(void* m, void* a) const {
        return mesh == reinterpret_cast<uintptr_t>(m) && asset == reinterpret_cast<uintptr_t>(a);
    }
};

inline bool cross_transform_valid(const pose::Transform& t) {
    const float norm = pose::norm2(t.rotation);
    return norm > 0.9f && norm < 1.1f && pose::finite(t.position)
        && pose::finite(t.scale) && t.scale.x > 0.001f && t.scale.y > 0.001f && t.scale.z > 0.001f;
}

inline bool cross_rotation_valid(pose::Q rotation) {
    const float norm = pose::norm2(rotation);
    return norm > 0.9f && norm < 1.1f;
}

inline bool cross_rig_valid(const CrossRig& rig) {
    if (!rig.mesh || !rig.asset || rig.count < static_cast<int>(cross_bones) || rig.count > pose::max_bones
        || rig.parent[0] != -1 || rig.parent[1] != 0 || rig.parent[cross_pelvis] != 1) return false;
    for (size_t i = 0; i < cross_bones; ++i) {
        const auto end = rig.index.begin() + i;
        if (rig.index[i] < 0 || rig.index[i] >= rig.count || std::find(rig.index.begin(), end, rig.index[i]) != end
            || (i && (rig.parent[i] < 0 || rig.parent[i] >= static_cast<int>(i)))
            || !cross_transform_valid(rig.reference[i])) return false;
    }
    for (size_t i=0; i<cross_tips; ++i) {
        const int tip=rig.tip_index[i];
        if (tip == -1) continue;
        if (tip<0 || tip>=rig.count || !cross_transform_valid(rig.tip_reference[i])
            || std::find(rig.index.begin(),rig.index.end(),tip)!=rig.index.end()
            || std::find(rig.tip_index.begin(),rig.tip_index.begin()+i,tip)!=rig.tip_index.begin()+i) return false;
    }
    if (rig.upper_neck != -1 && (rig.upper_neck <= rig.index[6] || rig.upper_neck >= rig.index[7]
        || rig.parent[7] != 6 || std::find(rig.index.begin(),rig.index.end(),rig.upper_neck)!=rig.index.end())) return false;
    const auto height = rig.reference[cross_pelvis].position.z - rig.reference[0].position.z;
    return height > 10.f && height < 300.f;
}

inline float cross_height(const CrossRig& rig) {
    return rig.reference[cross_pelvis].position.z - rig.reference[0].position.z;
}

inline pose::Q cross_axes(pose::V3 forward, pose::V3 normal) {
    using namespace pose;
    const auto x = unit(forward);
    const auto z = unit(normal - x*dot(normal,x));
    const auto y = cross(z,x);
    if (length(x) < 0.9f || length(z) < 0.9f) return {};
    const float trace = x.x + y.y + z.z;
    Q q;
    if (trace > 0.f) {
        const float s = 2.f*std::sqrt(trace+1.f);
        q = {(y.z-z.y)/s,(z.x-x.z)/s,(x.y-y.x)/s,s/4.f};
    } else if (x.x > y.y && x.x > z.z) {
        const float s = 2.f*std::sqrt(1.f+x.x-y.y-z.z);
        q = {s/4.f,(y.x+x.y)/s,(z.x+x.z)/s,(y.z-z.y)/s};
    } else if (y.y > z.z) {
        const float s = 2.f*std::sqrt(1.f+y.y-x.x-z.z);
        q = {(y.x+x.y)/s,s/4.f,(z.y+y.z)/s,(z.x-x.z)/s};
    } else {
        const float s = 2.f*std::sqrt(1.f+z.z-x.x-y.y);
        q = {(z.x+x.z)/s,(z.y+y.z)/s,s/4.f,(x.y-y.x)/s};
    }
    return unit(q);
}

inline pose::Q cross_palm(const CrossRig& rig, size_t first) {
    using namespace pose;
    // Hand-joint origins differ between body rigs. Finger segments define the distal direction.
    V3 forward{};
    for (size_t digit = 1; digit < 5; ++digit)
        forward = forward+unit(rig.reference[first+digit*3+1].position-rig.reference[first+digit*3].position);
    const auto across = rig.reference[first+3].position-rig.reference[first+12].position;
    return cross_axes(forward,cross(forward,across));
}

inline bool cross_retarget(const CrossRig& source, const CrossRig& target,
    const std::array<pose::Transform, cross_bones>& evaluated, pose::Transform* local, float weight, const std::array<pose::Transform,cross_tips>* tips = nullptr) {
    using namespace pose;
    std::array<Q, cross_bones> rotations;
    std::array<V3, cross_bones> scales;
    for (size_t i = 0; i < cross_bones; ++i)
        if (!cross_rotation_valid(local[target.index[i]].rotation)) return false;
    // Only the root chain scale and pelvis translation participate in placement.
    if (!cross_transform_valid(local[target.index[0]]) || !cross_transform_valid(local[target.index[1]])
        || !pose::finite(local[target.index[cross_pelvis]].position)) return false;
    const Q axis = unit(unit(target.reference[0].rotation)*inverse(unit(source.reference[0].rotation)));
    for (size_t i = 0; i < cross_first_finger; ++i) {
        auto& bone = local[target.index[i]];
        const int parent = target.parent[i];
        Q parent_rotation = parent < 0 ? Q{} : rotations[parent];
        if (i == 7 && target.upper_neck >= 0) {
            const auto neck = local[target.upper_neck].rotation;
            if (!cross_rotation_valid(neck)) return false;
            parent_rotation = unit(parent_rotation * neck);
        }
        const auto src_delta = unit(evaluated[i].rotation)*inverse(unit(source.reference[i].rotation));
        auto goal = axis*src_delta*inverse(axis)*unit(target.reference[i].rotation);
        bone.rotation = slerp(unit(bone.rotation), unit(inverse(parent_rotation)*goal), weight);
        rotations[i] = unit(parent_rotation*bone.rotation);
        scales[i] = parent < 0 ? bone.scale : product(scales[parent], bone.scale);
    }
    // Thumb has three weighted joints on both rig families. The other digits have
    // either three phalanges or a palm metacarpal followed by three phalanges.
    for (size_t hand=0; hand<2; ++hand) {
        const size_t first=cross_first_finger+hand*15;
        const Q source_palm=cross_palm(source,first), target_palm=cross_palm(target,first);
        for (size_t digit=0; digit<5; ++digit) {
            const size_t root=first+digit*3, tip=hand*4+(digit?digit-1:0);
            const bool source_four=digit && source.tip_index[tip]>=0;
            const bool target_four=digit && target.tip_index[tip]>=0;
            const bool different=source_four!=target_four;
            auto reference=[&](const CrossRig& rig,size_t joint)->const Transform& {
                return joint<3?rig.reference[root+joint]:rig.tip_reference[tip];
            };
            auto source_pose=[&](size_t joint)->const Transform& {
                return joint<3?evaluated[root+joint]:(tips?(*tips)[tip]:source.tip_reference[tip]);
            };
            auto joint_axes=[&](const CrossRig& rig,size_t joint,bool four,Q palm) {
                const auto& ref=reference(rig,joint);
                const size_t last=four?3:2;
                const auto direction=joint<last?reference(rig,joint+1).position-ref.position
                    :ref.position-reference(rig,joint-1).position;
                const auto inverse_bind=inverse(unit(ref.rotation));
                return cross_axes(rotate(inverse_bind,direction),rotate(inverse_bind,rotate(palm,pose::axes[2])));
            };
            Q target_parent=rotations[target.parent[root]];
            // A source without a metacarpal must not curl the target palm bone.
            if (different && target_four) {
                auto& bone=local[target.index[root]];
                const Q bind=inverse(unit(target.reference[target.parent[root]].rotation))*unit(target.reference[root].rotation);
                bone.rotation=slerp(unit(bone.rotation),unit(bind),weight);
                target_parent=rotations[root]=unit(target_parent*bone.rotation);
            }
            const size_t count=different?3:(source_four?4:3);
            for (size_t n=0;n<count;++n) {
                const size_t sj=n+(different && source_four?1:0);
                const size_t tj=n+(different && target_four?1:0);
                const auto& sr=reference(source,sj); const auto& tr=reference(target,tj);
                const Q sp=sj?unit(reference(source,sj-1).rotation):unit(source.reference[source.parent[root]].rotation);
                const Q ep=sj?unit(source_pose(sj-1).rotation):unit(evaluated[source.parent[root]].rotation);
                const Q tp=tj?unit(reference(target,tj-1).rotation):unit(target.reference[target.parent[root]].rotation);
                const Q motion=unit(inverse(inverse(sp)*unit(sr.rotation))*(inverse(ep)*unit(source_pose(sj).rotation)));
                const Q basis=unit(joint_axes(target,tj,target_four,target_palm)*inverse(joint_axes(source,sj,source_four,source_palm)));
                const int index=tj<3?target.index[root+tj]:target.tip_index[tip];
                auto& bone=local[index];
                if(!cross_rotation_valid(bone.rotation)) return false;
                const Q desired=unit(inverse(tp)*unit(tr.rotation)*basis*motion*inverse(basis));
                bone.rotation=slerp(unit(bone.rotation),desired,weight);
                target_parent=unit(target_parent*bone.rotation);
                if(tj<3) rotations[root+tj]=target_parent;
            }
        }
    }
    // Both root motion and pelvis motion contribute to this one component-space delta.
    const auto displacement = evaluated[cross_pelvis].position - source.reference[cross_pelvis].position;
    const int parent = target.parent[cross_pelvis];
    const auto shifted = rotate(inverse(rotations[parent]), rotate(axis, displacement))
        * (weight * cross_height(target) / cross_height(source));
    const auto scale = scales[parent];
    local[target.index[cross_pelvis]].position = local[target.index[cross_pelvis]].position
        + V3{shifted.x/scale.x,shifted.y/scale.y,shifted.z/scale.z};
    return true;
}

struct CrossRigs {
    uint64_t generation{};
    CrossRig source{}, target{};
    float crown{},thighRadius{};
};
struct CrossFrame {
    uint64_t generation{}, serial{}, tick{}, first_tick{};
    uint32_t engine_frame{};
    std::array<pose::Transform, cross_bones> pose{};
    std::array<pose::Q, pose::fingers> finger_local{};
    std::array<pose::Transform,cross_tips> tips{};
    std::array<pose::Q,cross_tips> tip_local{};
};

inline void cross_filter_fingers(const CrossRig& rig, CrossFrame& frame, const CrossFrame* previous) {
    using namespace pose;
    auto raw = frame.pose;
    const auto elapsed = previous ? frame.tick - previous->tick : 0;
    for (size_t i = cross_first_finger; i < cross_bones; ++i) {
        const auto parent = rig.parent[i];
        const auto index = i - cross_first_finger;
        Q rotation = unit(inverse(unit(raw[parent].rotation)) * unit(raw[i].rotation));
        if (previous && elapsed <= 50) {
            const Q from = previous->finger_local[index];
            float similarity = from.x*rotation.x + from.y*rotation.y + from.z*rotation.z + from.w*rotation.w;
            if (similarity < 0.f) {
                rotation = {-rotation.x,-rotation.y,-rotation.z,-rotation.w};
                similarity = -similarity;
            }
            // Limit filtering to changes of roughly two degrees per sample. The wrist and deliberate gestures stay immediate.
            if (similarity > 0.999848f)
                rotation = slerp(from, rotation, 1.f - std::exp(-static_cast<float>(elapsed) / 10.f));
        }
        frame.finger_local[index] = rotation;
        frame.pose[i].rotation = unit(unit(frame.pose[parent].rotation) * rotation);
    }
    for(size_t t=0;t<cross_tips;++t) {
        if(rig.tip_index[t]<0) continue;
        const size_t parent=cross_first_finger+(t/4)*15+(t%4+1)*3+2;
        Q rotation=unit(inverse(unit(raw[parent].rotation))*unit(frame.tips[t].rotation));
        if(previous && elapsed<=50) {
            const Q from=previous->tip_local[t];
            const float similarity=std::abs(from.x*rotation.x+from.y*rotation.y+from.z*rotation.z+from.w*rotation.w);
            if(similarity>0.999848f) rotation=slerp(from,rotation,1.f-std::exp(-static_cast<float>(elapsed)/10.f));
        }
        frame.tip_local[t]=rotation;
        frame.tips[t].rotation=unit(frame.pose[parent].rotation*rotation);
    }
}

// Read-only observations at the existing Fill boundary. Local changes on cloth/hair
// joints are measured separately from movement caused by their retargeted parents.
class CrossPhysicsProbe {
    static constexpr size_t limit = 16;
    struct Config {
        uint64_t generation{};
        size_t count{};
        std::array<int,limit> index{};
    };
    struct Metrics {
        uint64_t generation{}, samples{};
        int max_delta_mdeg{}, peak_index{-1}, valid_bones{};
    };
    Published<Config> config_;
    Published<Metrics> metrics_;
    std::atomic_flag reading_ = ATOMIC_FLAG_INIT;
    uint64_t previous_generation_{}, previous_tick_{};
    std::array<int,limit> previous_index_{};
    std::array<pose::Q,limit> previous_rotation_{};
    std::array<bool,limit> previous_valid_{};

public:
    void begin(uint64_t generation) { config_.write({generation}); }

    int watch(uint64_t generation,int index,const CrossRig& target) {
        if(index<0 || index>=target.count
            || std::find(target.index.begin(),target.index.end(),index)!=target.index.end()
            || std::find(target.tip_index.begin(),target.tip_index.end(),index)!=target.tip_index.end()) return 0;
        Config config;
        if(!config_.read(config) || config.generation!=generation || config.count==limit
            || std::find(config.index.begin(),config.index.begin()+config.count,index)!=config.index.begin()+config.count) return 0;
        config.index[config.count++]=index;
        config_.write(config);
        return static_cast<int>(config.count);
    }

    void observe(uint64_t generation,const pose::Transform* local,size_t count,uint64_t now) {
        Config config;
        if(!config_.read(config) || config.generation!=generation || !config.count
            || reading_.test_and_set(std::memory_order_acquire)) return;
        struct Release {
            std::atomic_flag& flag;
            ~Release() { flag.clear(std::memory_order_release); }
        } release{reading_};
        if(previous_generation_!=generation) {
            previous_generation_=generation;
            previous_tick_=0;
            previous_valid_.fill(false);
        }
        if(now<previous_tick_ || (previous_tick_ && now-previous_tick_<16)) return;
        Metrics metrics;
        if(!metrics_.read(metrics) || metrics.generation!=generation) metrics={generation};
        metrics.valid_bones=0;
        for(size_t i=0;i<config.count;++i) {
            const int index=config.index[i];
            if(static_cast<size_t>(index)>=count || !cross_rotation_valid(local[index].rotation)) continue;
            ++metrics.valid_bones;
            const auto rotation=pose::unit(local[index].rotation);
            if(previous_valid_[i] && previous_index_[i]==index) {
                const auto delta=pose::unit(pose::inverse(previous_rotation_[i])*rotation);
                const int angle=static_cast<int>(2000.f*std::atan2(pose::length({delta.x,delta.y,delta.z}),std::abs(delta.w))/pose::radians);
                if(angle>metrics.max_delta_mdeg) { metrics.max_delta_mdeg=angle; metrics.peak_index=index; }
            }
            previous_rotation_[i]=rotation;
            previous_index_[i]=index;
            previous_valid_[i]=true;
        }
        previous_tick_=now;
        ++metrics.samples;
        metrics_.write(metrics);
    }

    int metric(uint64_t generation,int operation) const {
        Metrics metrics;
        if(!metrics_.read(metrics) || metrics.generation!=generation) return 0;
        if(operation==15) return static_cast<int>((std::min)(metrics.samples,uint64_t{std::numeric_limits<int>::max()}));
        return operation==16?metrics.max_delta_mdeg:operation==17?metrics.peak_index:operation==18?metrics.valid_bones:0;
    }
};

#include "WuWaLivePropGripIk.hpp"

// Compare the engine's component-space pose to a completed target Fill. The
// source proxy's tick is not a target frame ID. Reject ambiguous body matches.
class SoftPoseHistory {
    static constexpr std::array<size_t,7> anchors{2,5,7,11,15,18,22};
    struct Joint {
        pose::Q incoming, solved, filled;
    };
    struct Snapshot {
        uint64_t generation{}, serial{}, tick{};
        std::array<pose::Transform,anchors.size()> body;
        std::array<Joint,wuwa_live_soft::max_points> joints;
    };
    std::array<Snapshot,8> frames_{};
    unsigned cursor_{};

    static float angle(pose::Q a,pose::Q b) {
        const auto d=pose::inverse(a)*b;
        return 2.f*std::atan2(pose::length({d.x,d.y,d.z}),std::abs(d.w))/pose::radians;
    }
    static pose::Q relative(const pose::Transform* data,int parent,int index) {
        return pose::inverse(data[parent].rotation)*data[index].rotation;
    }
public:
    void capture(const wuwa_live_soft::PhysicsRig& rig,const CrossRig& target,uint64_t serial,uint64_t tick,
        const pose::Transform* incoming,const pose::Transform* solved,const pose::Transform* filled) {
        auto& frame=frames_[cursor_++%frames_.size()];
        frame.generation=rig.generation;
        frame.serial=serial;
        frame.tick=tick;
        for(size_t i=0;i<anchors.size();++i) frame.body[i]=filled[target.index[anchors[i]]];
        for(int i=0;i<rig.count;++i) {
            const auto& node=rig.nodes[i];
            if(node.point<0) continue;
            frame.joints[node.point]={incoming[i].rotation,solved[i].rotation,relative(filled,node.parent,i)};
        }
    }
    int compare(const wuwa_live_soft::PhysicsRig& rig,const CrossRig& target,uint64_t serial,uint64_t tick,
        const pose::Transform* readback,int* report) const {
        const Snapshot* match=nullptr;
        float best=0.08f;
        bool tied=false;
        for(const auto& frame:frames_) {
            if(frame.generation!=rig.generation || frame.serial>=serial || tick<frame.tick || tick-frame.tick>200) continue;
            float error=0.f;
            for(size_t i=0;i<anchors.size();++i) {
                const auto& a=frame.body[i];
                const auto& b=readback[target.index[anchors[i]]];
                if(!cross_transform_valid(a) || !cross_transform_valid(b)) { error=1.f; break; }
                error=std::max({error,angle(a.rotation,b.rotation),pose::length(a.position-b.position)});
            }
            if(error>0.08f) continue;
            if(match && std::abs(error-best)<0.001f) { tied=true; continue; }
            if(!match || error<best) { match=&frame; best=error; tied=false; }
        }
        if(!match) return -1;
        if(tied) return -2;
        report[0]=static_cast<int>(serial-match->serial);
        report[1]=static_cast<int>(best*1000.f);
        for(int i=0;i<rig.count;++i) {
            const auto& node=rig.nodes[i];
            if(node.point<0) continue;
            const auto& j=match->joints[node.point];
            if(!cross_rotation_valid(j.incoming) || !cross_rotation_valid(j.solved)) continue;
            const auto delta=angle(j.incoming,j.solved);
            if(delta<0.5f) continue;
            using Kind=wuwa_live_soft::Kind;
            const int group=node.kind==Kind::hair || node.kind==Kind::fringe ? 0 : node.kind==Kind::skirt ? 1 : 2;
            int* row=report+2+group*7;
            ++row[0];
            row[6]=std::max(row[6],static_cast<int>(delta*1000.f));
            const auto observed=relative(readback,node.parent,i);
            if(!cross_rotation_valid(j.filled) || angle(j.filled,j.solved)>0.1f) ++row[1];
            else if(!cross_rotation_valid(observed) ||
                pose::length(readback[i].position-readback[node.parent].position)<0.001f) ++row[2];
            else if(angle(observed,j.filled)<0.1f) ++row[3];
            else if(angle(observed,j.incoming)<0.1f) ++row[4];
            else ++row[5];
        }
        return 1;
    }
};

class CrossSession {
    Published<CrossRigs> rigs_;
    std::array<Published<CrossFrame>, 2> frames_;
    Published<CrossGripFrame> grip_;
    Published<CrossGripBaseline> grip_baseline_;
    std::atomic<uint64_t> grip_baseline_requested_{0};
    std::atomic_flag grip_baseline_writer_ = ATOMIC_FLAG_INIT;
    std::atomic<unsigned> frame_slot_{0};
    std::atomic_flag publishing_ = ATOMIC_FLAG_INIT;
    std::atomic<uint64_t> next_generation_{0}, serial_{0};
    std::atomic<uint64_t> active_{0}, first_sample_{0}, first_write_{0}, stop_tick_{0};
    std::atomic<uintptr_t> source_{0}, target_{0};
    std::atomic<bool> paused_{false}, held_{false};
    std::atomic<bool> api_sampling_{false};
    std::atomic<uint64_t> resume_tick_{0};
    std::atomic<int> source_fills_{0}, samples_{0}, target_fills_{0}, reject_{0};
    std::atomic<int> source_pose_delta_mdeg_{0};
    std::atomic<int> grip_writes_{0};
    CrossPhysicsProbe physics_probe_;
    // Keep the large solver arrays off the worker stack. Allocate only on the
    // game thread and never block an animation worker on a rig change.
    struct SoftWorkspace {
        wuwa_live_soft::PhysicsRig rig;
        wuwa_live_soft::PhysicsState state;
        SoftPoseHistory history;
    };
    std::unique_ptr<SoftWorkspace> soft_;
    Published<wuwa_live_soft::PhysicsFrame> soft_frame_;
    wuwa_live_soft::Body soft_body_;
    wuwa_live_soft::Counters soft_counts_;
    std::mutex soft_mutex_;
    std::atomic<uint64_t> soft_generation_{0};
    std::atomic<int> soft_committed_{0};


    // Two local-pose buffers live on the game heap, never on a Fill worker's
    // stack. Retain only rotations that Live changed, plus pelvis translation.
    struct DisplayPose {
        uint64_t generation{};
        uintptr_t mesh{},asset{};
        int count{},pelvis{};
        pose::V3 position{};
        std::array<pose::Q,pose::max_bones> rotations{};
        std::array<bool,pose::max_bones> changed{};
        void capture(const CrossRigs& rigs,const LocalArray& local,const pose::Transform* result) {
            const auto* input=static_cast<const pose::Transform*>(local.data);
            generation=rigs.generation;mesh=rigs.target.mesh;asset=rigs.target.asset;
            count=local.num;pelvis=rigs.target.index[cross_pelvis];
            position=result[pelvis].position;
            for(int i=0;i<count;++i){
                changed[i]=std::memcmp(&input[i].rotation,&result[i].rotation,sizeof(pose::Q))!=0;
                if(changed[i])rotations[i]=result[i].rotation;
            }
        }
        void mix(const LocalArray& local,pose::Transform* result,float previous,float incoming) const {
            const auto* input=static_cast<const pose::Transform*>(local.data);
            for(int i=0;i<count;++i){
                if(!changed[i]&&!std::memcmp(&input[i].rotation,&result[i].rotation,sizeof(pose::Q)))continue;
                const auto q=input[i].rotation;
                if(!cross_rotation_valid(q))continue;
                const auto start=changed[i]?pose::slerp(q,rotations[i],previous):q;
                result[i].rotation=pose::slerp(start,result[i].rotation,incoming);
            }
            const auto p=input[pelvis].position;
            const auto start=p+(position-p)*previous;
            result[pelvis].position=start+(result[pelvis].position-start)*incoming;
        }
    };
    std::unique_ptr<DisplayPose> displayed_,outgoing_;
    std::mutex transition_mutex_;
    std::atomic<uint64_t> switch_tick_{0};
    std::atomic<bool> next_proxy_{false};
    // The old pose must not dip towards the game's idle while a new proxy
    // loads. A slow or failed load still yields smoothly back to the game.
    float outgoing_weight(uint64_t elapsed) const {
        const auto grace=next_proxy_.load()?cross_load_grace_ms:0;
        return elapsed<=grace?1.f:1.f-pose::smooth_weight(static_cast<float>(elapsed-grace)/cross_switch_ms);
    }

    static bool valid_array(const LocalArray* array, int mapped_count) {
        return array && array->data && array->num >= mapped_count && array->num <= pose::max_bones
            && array->max >= array->num;
    }

    void capture(const CrossRigs& rigs, const LocalArray* component, uint64_t now) {
        if (stop_tick_.load() || held_.load()
            || publishing_.test_and_set(std::memory_order_acquire)) return;
        struct Release {
            std::atomic_flag& flag;
            ~Release() { flag.clear(std::memory_order_release); }
        } release{publishing_};
        if (active_.load() != rigs.generation || stop_tick_.load() || held_.load()) return;
        if (!valid_array(component, rigs.source.mapped_count)) { reject_.store(-3); return; }
        CrossFrame frame;
        const auto* data = static_cast<const pose::Transform*>(component->data);
        for (size_t i = 0; i < cross_bones; ++i) {
            frame.pose[i] = data[rigs.source.index[i]];
            if (!cross_rotation_valid(frame.pose[i].rotation)
                || (i == cross_pelvis && !pose::finite(frame.pose[i].position))) {
                reject_.store(static_cast<int>(i) + 1);
                return;
            }
        }
        for(size_t i=0;i<cross_tips;++i) if(rigs.source.tip_index[i]>=0) {
            frame.tips[i]=data[rigs.source.tip_index[i]];
            if(!cross_rotation_valid(frame.tips[i].rotation)) { reject_.store(-5); return; }
        }
        frame.generation = rigs.generation;
        frame.serial = serial_.fetch_add(1) + 1;
        frame.tick = now;
        const unsigned previous = frame_slot_.load(std::memory_order_relaxed);
        CrossFrame old;
        const bool has_previous = frames_[previous].read(old) && old.generation == rigs.generation && now >= old.tick;
        frame.first_tick = has_previous ? old.first_tick : now;
        cross_filter_fingers(rigs.source, frame, has_previous ? &old : nullptr);
        const unsigned next = previous ^ 1u;
        frames_[next].write(frame);
        if (active_.load() != rigs.generation || stop_tick_.load() || held_.load()) return;
        frame_slot_.store(next, std::memory_order_release);
        first_sample_.store(rigs.generation, std::memory_order_release);
        samples_.fetch_add(1, std::memory_order_relaxed);
    }

public:
    uint64_t begin(CrossRig source, CrossRig target, bool api_sampling = false) {
        if (source.mesh == target.mesh || !cross_rig_valid(source) || !cross_rig_valid(target)
            || source.parent != target.parent) return 0;
        active_.store(0);
        soft_generation_.store(0);
        {
            std::scoped_lock guard(transition_mutex_);
            if(!displayed_) {
                displayed_=std::make_unique<DisplayPose>();
                outgoing_=std::make_unique<DisplayPose>();
            }
            if(outgoing_->mesh!=target.mesh || outgoing_->asset!=target.asset ||
                outgoing_->pelvis!=target.index[cross_pelvis]) switch_tick_.store(0);
        }
        api_sampling_.store(api_sampling);
        source.mapped_count = (std::max)(*std::max_element(source.index.begin(), source.index.end()),*std::max_element(source.tip_index.begin(),source.tip_index.end())) + 1;
        target.mapped_count = (std::max)(*std::max_element(target.index.begin(), target.index.end()),*std::max_element(target.tip_index.begin(),target.tip_index.end())) + 1;
        const uint64_t id = next_generation_.fetch_add(1) + 1;
        physics_probe_.begin(id);
        rigs_.write({id,source,target});
        source_.store(source.mesh);
        target_.store(target.mesh);
        paused_.store(false);
        held_.store(false);
        resume_tick_.store(0);
        source_fills_.store(0);
        samples_.store(0);
        target_fills_.store(0);
        reject_.store(0);
        source_pose_delta_mdeg_.store(0);
        grip_writes_.store(0);
        stop_tick_.store(0);
        first_sample_.store(0);
        first_write_.store(0);
        active_.store(id);
        return id;
    }

    void clear() { active_.store(0); switch_tick_.store(0); source_.store(0); target_.store(0); soft_generation_.store(0); }

    int configure_soft(uint64_t generation,int count,const int* parents,const pose::Transform* refs,
        const char* names,size_t bytes,bool native_cloth) {
        CrossRigs rigs;
        if (!generation || active_.load()!=generation || !rigs_.read(rigs) || rigs.generation!=generation ||
            count!=rigs.target.count) return 0;
        std::lock_guard guard(soft_mutex_);
        if(active_.load()!=generation) return 0;
        if(!soft_) soft_.reset(new (std::nothrow) SoftWorkspace);
        if(!soft_) return 0;
        soft_generation_.store(0);
        soft_->state.reset();
        soft_counts_.reset();
        soft_committed_=0;
        const auto& target=rigs.target;
        if(!soft_->rig.build(generation,target.mesh,target.asset,count,parents,refs,names,bytes,
            target.index.data(),target.index.size(),target.tip_index.data(),target.tip_index.size(),native_cloth)) return 0;
        // Indices refer to the fixed managed body mapping, not to mesh bone indices.
        constexpr std::array<int,wuwa_live_soft::Body::count> body_slots{2,3,5,6,7,8,12,9,13,10,14,16,20,17,21,18,22,11,15};
        for(size_t i=0;i<body_slots.size();++i) soft_body_.index[i]=target.index[body_slots[i]];
        soft_body_.height=pose::length(target.reference[7].position-target.reference[18].position);
        soft_body_.shoulder=pose::length(target.reference[9].position-target.reference[13].position);
        soft_body_.hip=pose::length(target.reference[16].position-target.reference[20].position);
        if(!soft_->state.prepare(soft_->rig,soft_body_,soft_counts_)) return 0;
        soft_counts_.planned=soft_->rig.points;
        soft_counts_.skipped=soft_->rig.skipped;
        soft_generation_.store(generation);
        return soft_->rig.points;
    }

    void publish_soft(wuwa_live_soft::PhysicsFrame frame) {
        if (!frame.generation || soft_generation_.load()!=frame.generation || active_.load()!=frame.generation) return;
        const auto norm=pose::norm2(frame.rotation);
        if(!std::isfinite(frame.x) || !std::isfinite(frame.y) || !std::isfinite(frame.z) ||
            !(norm>0.9f && norm<1.1f) || !pose::finite(frame.scale) ||
            frame.scale.x<=0.001f || frame.scale.y<=0.001f || frame.scale.z<=0.001f) return;
        // The game thread sends one sample per engine frame. Do not lose a sample
        // when the animation worker is still solving the previous pose.
        frame.rotation=pose::unit(frame.rotation);
        soft_frame_.write(frame);
    }

    int compare_soft(uint64_t id,uint64_t serial,uint64_t tick,const pose::Transform* readback,int count,int* report) {
        CrossRigs rigs;
        if(!id || id!=active_.load() || !rigs_.read(rigs) || rigs.generation!=id || count!=rigs.target.count) return 0;
        std::unique_lock guard(soft_mutex_,std::try_to_lock);
        if(!guard || soft_generation_.load()!=id) return 0;
        return soft_->history.compare(soft_->rig,rigs.target,serial,tick,readback,report);
    }

    int soft_status(uint64_t generation,int operation) const {
        if(!generation || generation!=soft_generation_.load() || generation!=active_.load()) return 0;
        switch(operation) {
        case 21: return soft_counts_.planned.load();
        case 22: return soft_counts_.skipped.load();
        case 23: return soft_counts_.contacts.load();
        case 24: return soft_counts_.fallbacks.load();
        case 25: return soft_counts_.resets.load();
        case 26: return soft_committed_.load();
        case 27: return soft_counts_.steps.load();
        case 28: return soft_counts_.consumed.load();
        case 29: return soft_counts_.reset_dt.load();
        case 30: return soft_counts_.reset_move.load();
        case 31: return soft_counts_.reset_rot.load();
        case 32: return soft_counts_.reset_epoch.load();
        case 33: return soft_counts_.residual_contacts.load();
        default: return 0;
        }
    }

    bool publish_grip(uint64_t id, uint32_t engine_frame, const CrossGripGoal* goals, int count, uint64_t now) {
        CrossGripFrame update{id,now,engine_frame};
        if (!id || active_.load()!=id || !engine_frame || count<0 ||
            static_cast<size_t>(count)>update.goals.size() || (count && !goals)) return false;
        for (int i=0; i<count; ++i) {
            const auto goal=goals[i];
            if (goal.hand<0 || goal.hand>1 || goal.digit< -1 || goal.digit>4 || !pose::finite(goal.point)
                || !(goal.weight>0.f && goal.weight<=1.f)) return false;
            update.goals[i]=goal;
        }
        update.count=static_cast<uint32_t>(count);
        grip_.write(update);
        return true;
    }
    bool read_grip_baseline(uint64_t id, CrossGripBaseline& sample) {
        if (!id || active_.load()!=id) return false;
        grip_baseline_requested_.store(id,std::memory_order_release);
        return grip_baseline_.read(sample) && sample.generation==id;
    }
    void retire(uint64_t generation) {
        // An outgoing Fill must never retire a newer session.
        active_.compare_exchange_strong(generation, 0);
    }

    bool outgoing() const noexcept { return stop_tick_.load()!=0; }
    bool is_active() const noexcept { return active_.load(std::memory_order_relaxed) != 0; }
    bool matches_target(uintptr_t ptr) const noexcept { return ptr && target_.load(std::memory_order_relaxed) == ptr; }

    bool relevant(void* mesh) const {
        const auto ptr = reinterpret_cast<uintptr_t>(mesh);
        return ptr && active_.load(std::memory_order_relaxed) &&
            ((!api_sampling_.load() && ptr == source_.load(std::memory_order_relaxed)) || ptr == target_.load(std::memory_order_relaxed));
    }

    bool sample(uint64_t generation, uintptr_t mesh, uintptr_t asset, uint32_t engine_frame,
        const pose::Transform* component_pose, size_t count, uint64_t now) {
        if (!api_sampling_.load() || !component_pose || (count != cross_bones && count != cross_bones+cross_tips) || !engine_frame
            || active_.load() != generation || stop_tick_.load() || held_.load()) return false;
        CrossRigs rigs;
        if (!rigs_.read(rigs) || rigs.generation != generation || rigs.source.mesh != mesh || rigs.source.asset != asset)
            return false;
        if (publishing_.test_and_set(std::memory_order_acquire)) return false;
        struct Release {
            std::atomic_flag& flag;
            ~Release() { flag.clear(std::memory_order_release); }
        } release{publishing_};
        CrossFrame old, frame;
        const unsigned previous = frame_slot_.load(std::memory_order_relaxed);
        const bool has_previous = frames_[previous].read(old) && old.generation == generation;
        if (has_previous && (old.engine_frame == engine_frame || now < old.tick)) return false;
        for (size_t i = 0; i < cross_bones; ++i) {
            if (!cross_rotation_valid(component_pose[i].rotation) || !pose::finite(component_pose[i].position)
                || !pose::finite(component_pose[i].scale)) {
                reject_.store(static_cast<int>(i) + 1);
                return false;
            }
            frame.pose[i] = component_pose[i];
            if (i >= cross_first_finger && (i-cross_first_finger)%3 != 2
                && pose::length(component_pose[i+1].position-component_pose[i].position) < 0.001f) {
                reject_.store(-4);
                return false;
            }
        }
        for(size_t i=0;i<cross_tips;++i) if(rigs.source.tip_index[i]>=0) {
            if(count!=cross_bones+cross_tips || !cross_rotation_valid(component_pose[cross_bones+i].rotation)) {
                reject_.store(-5); return false;
            }
            frame.tips[i]=component_pose[cross_bones+i];
        }
        float max_delta = 0.f;
        for (size_t i = 0; i < cross_bones; ++i) {
            const auto delta = pose::unit(pose::inverse(pose::unit(rigs.source.reference[i].rotation))*pose::unit(frame.pose[i].rotation));
            max_delta = (std::max)(max_delta,2.f*std::atan2(pose::length({delta.x,delta.y,delta.z}),std::abs(delta.w))/pose::radians);
        }
        source_pose_delta_mdeg_.store(static_cast<int>(max_delta*1000.f));
        frame.generation = generation;
        frame.engine_frame = engine_frame;
        frame.tick = now;
        frame.first_tick = has_previous ? old.first_tick : now;
        frame.serial = serial_.fetch_add(1) + 1;
        cross_filter_fingers(rigs.source, frame, has_previous ? &old : nullptr);
        const unsigned next = previous ^ 1u;
        frames_[next].write(frame);
        if (active_.load() != generation || stop_tick_.load() || held_.load()) return false;
        frame_slot_.store(next, std::memory_order_release);
        first_sample_.store(generation, std::memory_order_release);
        samples_.fetch_add(1, std::memory_order_relaxed);
        reject_.store(0);
        return true;
    }
    void switch_action(uint64_t generation,uint64_t now,bool next_proxy=false) {
        if(!generation || active_.load()!=generation)return;
        std::scoped_lock guard(transition_mutex_);
        if(active_.load()!=generation)return;
        if(displayed_->generation==generation) {
            displayed_.swap(outgoing_);
            next_proxy_.store(next_proxy);
            switch_tick_.store(now);
            stop_tick_.store(now);
        }else if(!switch_tick_.load())clear();
    }
    void stop(uint64_t generation, bool fade, uint64_t now) {
        if (!generation || active_.load() != generation) return;
        switch_tick_.store(0);
        if (!fade || !first_write_.load()) { clear(); return; }
        uint64_t unset = 0;
        stop_tick_.compare_exchange_strong(unset, now ? now : 1u);
    }
    void pause(uint64_t generation, bool paused, uint64_t now = 0) {
        if (!generation || active_.load() != generation) return;
        if (!paused) {
            resume_tick_.store(now);
            held_.store(false);
        }
        paused_.store(paused);
    }
    void hold(uint64_t generation) {
        if (generation && active_.load() == generation && first_sample_.load() == generation) {
            paused_.store(true);
            held_.store(true);
        }
    }
    int diagnostic(uint64_t generation, int metric) const {
        if (!generation || active_.load() != generation) return 0;
        if(metric>=15 && metric<=18) return physics_probe_.metric(generation,metric);
        switch (metric) {
        case 10: return source_fills_.load();
        case 11: return samples_.load();
        case 12: return reject_.load();
        case 13: return target_fills_.load();
        case 14: return source_pose_delta_mdeg_.load();
        case 20: return grip_writes_.load();
        default: return 0;
        }
    }
    int watch_physics(uint64_t generation,int index) {
        CrossRigs rigs;
        if(!generation || active_.load()!=generation || !rigs_.read(rigs) || rigs.generation!=generation) return 0;
        return physics_probe_.watch(generation,index,rigs.target);
    }
    int status(uint64_t generation, uint64_t now = 0) const {
        if (!generation || active_.load() != generation) return 0;
        if (now && !paused_.load() && !stop_tick_.load()) {
            CrossFrame frame;
            if (frames_[frame_slot_.load(std::memory_order_acquire)].read(frame) && frame.generation == generation) {
                const uint64_t last_signal = (std::max)(frame.tick, resume_tick_.load());
                if (now > last_signal && now-last_signal > cross_stale_ms+cross_exit_ms) return 4;
            }
        }
        if (first_write_.load() == generation) return 3;
        if (first_sample_.load() == generation) return 2;
        return 1;
    }

    bool evaluate(Fill original, void* mesh, void* asset, void* local, void* comp, uint64_t now) {
        const auto id = active_.load(std::memory_order_acquire);
        const auto ptr = reinterpret_cast<uintptr_t>(mesh);
        if (!id || (ptr != source_.load(std::memory_order_relaxed) && ptr != target_.load(std::memory_order_relaxed)))
            return false;
        CrossRigs rigs;
        if (!rigs_.read(rigs) || rigs.generation != id) return false;
        const auto* array = static_cast<const LocalArray*>(local);
        if (ptr == rigs.source.mesh) {
            if (api_sampling_.load()) return false;
            source_fills_.fetch_add(1, std::memory_order_relaxed);
            if (!rigs.source.matches(mesh, asset)) { reject_.store(-1); return false; }
            if (!valid_array(array, rigs.source.mapped_count)) { reject_.store(-2); return false; }
            original(mesh, asset, local, comp);
            capture(rigs, static_cast<const LocalArray*>(comp), now);
            return true;
        }
        target_fills_.fetch_add(1, std::memory_order_relaxed);
        const auto* component = static_cast<const LocalArray*>(comp);
        if (!rigs.target.matches(mesh, asset)) { reject_.store(-6); return false; }
        if (!valid_array(array, rigs.target.mapped_count)) { reject_.store(-7); return false; }
        // Fill owns and may resize its output. Empty and previous-size outputs
        // are legitimate; only input LocalSpace needs the mapped joints now.
        if (!component || component->num<0 || component->num>pose::max_bones || component->max<component->num
            || (component->max>0 && !component->data)) { reject_.store(-8); return false; }
        CrossFrame frame;
        const bool ready=frames_[frame_slot_.load(std::memory_order_acquire)].read(frame) &&
            frame.generation==id && now>=frame.tick;
        uint64_t stop = stop_tick_.load();
        const auto switched=switch_tick_.load();
        if(switched && now>=switched && (stop || !ready || now==frame.first_tick)){
            if(outgoing_weight(now-switched)<=0) {
                if (stop) retire(id);
                return false;
            }
            return replay_switch(rigs,original,mesh,asset,*array,comp,now,switched);
        }
        if(!ready)return false;
        const uint64_t last_signal = (std::max)(frame.tick, resume_tick_.load());
        if (!paused_.load() && now > last_signal && now-last_signal > cross_stale_ms) {
            const uint64_t stale = last_signal + cross_stale_ms;
            stop = stop ? (std::min)(stop, stale) : stale;
        }
        if (stop && now >= stop + cross_exit_ms) {
            if (stop_tick_.load()) retire(id);
            return false;
        }
        // Use a private LocalSpace array. The engine's original bytes are untouched,
        // including when another worker reads the same buffer during this evaluation.
        const auto started = frame.first_tick;
        const auto fade_at = stop ? (std::min)(now,stop) : now;
        float weight = pose::smooth_weight(static_cast<float>(fade_at >= started ? fade_at-started : 0)/cross_enter_ms);
        if (stop && now >= stop) weight *= 1.f-pose::smooth_weight(static_cast<float>(now-stop)/cross_exit_ms);
        if (!weight || active_.load() != id) return false;
        physics_probe_.observe(id,static_cast<const pose::Transform*>(array->data),static_cast<size_t>(array->num),now);
        const bool joining=switched && !stop && frame.first_tick>=switched && outgoing_weight(frame.first_tick-switched)>0;
        return apply(rigs, frame, weight, original, mesh, asset, *array, comp, now, !stop, joining?switched:0);
    }

private:
    __declspec(noinline) bool replay_switch(const CrossRigs& rigs,Fill original,void* mesh,void* asset,
        const LocalArray& local,void* comp,uint64_t now,uint64_t switched) {
        std::array<pose::Transform,pose::max_bones> copy;
        std::memcpy(copy.data(),local.data,static_cast<size_t>(local.num)*sizeof(copy[0]));
        {
            std::unique_lock guard(transition_mutex_,std::try_to_lock);
            if(!guard || active_.load()!=rigs.generation || switch_tick_.load()!=switched ||
                outgoing_->count!=local.num || !pose::finite(copy[outgoing_->pelvis].position))return false;
            const float previous=outgoing_weight(now-switched);
            outgoing_->mix(local,copy.data(),previous,0);
        }
        LocalArray working{copy.data(),local.num,local.num};
        original(mesh,asset,&working,comp);
        return true;
    }

    __declspec(noinline) bool apply(const CrossRigs& rigs, const CrossFrame& frame, float weight,
        Fill original, void* mesh, void* asset, const LocalArray& local, void* comp, uint64_t now, bool allow_grip, uint64_t switched) {
        std::array<pose::Transform, pose::max_bones> copy;
        std::memcpy(copy.data(), local.data, static_cast<size_t>(local.num) * sizeof(copy[0]));
        for(size_t i=0;i<cross_bones;++i) {
            if(!cross_rotation_valid(copy[rigs.target.index[i]].rotation)) {
                reject_.store(1000+static_cast<int>(i));
                return false;
            }
        }
        const auto blend_ms=next_proxy_.load()?cross_join_ms:cross_switch_ms;
        const bool joining=switched && now-frame.first_tick<blend_ms;
        const float solve_weight=joining?1.f:weight;
        if (!cross_retarget(rigs.source, rigs.target, frame.pose, copy.data(), solve_weight, &frame.tips)
            || active_.load() != rigs.generation) { reject_.store(-10); return false; }
        if (allow_grip && frame.engine_frame && grip_baseline_requested_.load(std::memory_order_acquire)==rigs.generation &&
            !grip_baseline_writer_.test_and_set(std::memory_order_acquire)) {
            // Capture before IK. The next prop fit must not read its own previous correction.
            grip_baseline_.write(capture_grip_baseline(rigs.target,copy.data(),rigs.generation,frame.engine_frame));
            grip_baseline_writer_.clear(std::memory_order_release);
        }
        CrossGripFrame grip;
        int grip_edits=0;
        if (allow_grip && weight>=0.95f && frame.engine_frame && grip_.read(grip) && grip.count &&
            grip.generation==rigs.generation && now>=grip.tick && now-grip.tick<=90) {
            const auto lag=(std::min)(frame.engine_frame-grip.engine_frame,grip.engine_frame-frame.engine_frame);
            if (lag<=3u) {
                const float freshness=pose::smooth_weight(static_cast<float>(90-(now-grip.tick))/50.f);
                const float frame_weight=lag<=1u ? 1.f : static_cast<float>(4u-lag)/3.f;
                grip_edits=apply_cross_grip(grip,rigs.target,copy.data(),freshness*frame_weight);
            }
        }
        int soft_writes=0;
        uint64_t motion_serial=0;
        const bool simulate=soft_generation_.load()==rigs.generation;
        if(simulate) {
            std::unique_lock guard(soft_mutex_,std::try_to_lock);
            const bool frozen=paused_.load() || stop_tick_.load()!=0;
            wuwa_live_soft::PhysicsFrame motion;
            if(guard && active_.load()==rigs.generation && soft_->rig.generation==rigs.generation &&
                soft_->rig.count==local.num && soft_frame_.read(motion) && motion.generation==rigs.generation &&
                now>=motion.tick && (frozen || now-motion.tick<=100)) {
                motion_serial=motion.serial;
                soft_writes=soft_->state.evaluate(soft_->rig,soft_body_,motion,copy.data(),solve_weight,frozen,soft_counts_);
            }
        }
        {
            std::unique_lock guard(transition_mutex_,std::try_to_lock);
            if(guard && active_.load()==rigs.generation && !stop_tick_.load()){
                if(joining && outgoing_->count==local.num && switch_tick_.load()==switched){
                    // Match the amount of the old pose still on screen at the
                    // first incoming sample. Never pass through idle on a fast cut.
                    const float prior=outgoing_weight(frame.first_tick-switched);
                    weight=pose::smooth_weight(static_cast<float>(now-frame.first_tick)/blend_ms);
                    outgoing_->mix(local,copy.data(),prior,weight);
                }
                displayed_->capture(rigs,local,copy.data());
            }
        }
        LocalArray working{copy.data(), local.num, local.num};
        original(mesh, asset, &working, comp);
        if(simulate && soft_generation_.load()==rigs.generation) {
            const bool complete=valid_array(static_cast<const LocalArray*>(comp),rigs.target.count);
            soft_committed_=complete?soft_writes:0;
            if(complete && soft_writes && weight>=0.999f && now-frame.first_tick<3200) {
                std::unique_lock guard(soft_mutex_,std::try_to_lock);
                if(guard && soft_generation_.load()==rigs.generation)
                    soft_->history.capture(soft_->rig,rigs.target,motion_serial,now,
                        static_cast<const pose::Transform*>(local.data),copy.data(),
                        static_cast<const pose::Transform*>(static_cast<const LocalArray*>(comp)->data));
            }
        }
        if (valid_array(static_cast<const LocalArray*>(comp),rigs.target.mapped_count)) {
            reject_.store(0);
            first_write_.store(rigs.generation, std::memory_order_release);
            if (grip_edits) grip_writes_.fetch_add(grip_edits,std::memory_order_relaxed);
        } else reject_.store(-9);
        return true;
    }
};

inline constexpr size_t max_guest_slots = 4;
inline CrossSession cross;
inline std::array<CrossSession, max_guest_slots> guest_cross_pool;
inline CrossSession& guest_cross = guest_cross_pool[0];

inline int64_t encode_guest_generation(size_t slot, uint64_t raw) noexcept {
    return raw ? static_cast<int64_t>((raw << 3) | ((slot & 3u) + 1u)) : 0;
}

inline int decode_guest_slot(int64_t encoded) noexcept {
    if (encoded <= 0) return -1;
    const int tag = static_cast<int>(encoded & 7);
    return (tag >= 1 && tag <= static_cast<int>(max_guest_slots)) ? (tag - 1) : -1;
}

inline uint64_t decode_guest_generation(int64_t encoded) noexcept {
    return encoded > 0 ? static_cast<uint64_t>(encoded >> 3) : 0;
}

inline size_t pick_guest_cross_slot(uintptr_t target_mesh) noexcept {
    for (size_t i = 0; i < max_guest_slots; ++i)
        if (guest_cross_pool[i].matches_target(target_mesh)) return i;
    for (size_t i = 0; i < max_guest_slots; ++i)
        if (!guest_cross_pool[i].is_active()) return i;
    // A discarded target may never receive another Fill to retire its fade.
    for (size_t i = 0; i < max_guest_slots; ++i)
        if (guest_cross_pool[i].outgoing()) return i;
    return max_guest_slots;
}

inline void clear_all_guest_cross() noexcept {
    for (auto& slot : guest_cross_pool) slot.clear();
}

} // namespace wuwa_live_native_bones
