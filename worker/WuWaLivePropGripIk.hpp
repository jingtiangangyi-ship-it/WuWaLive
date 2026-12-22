// Included inside wuwa_live_native_bones, after CrossRig.
struct CrossGripGoal {
    int32_t hand{}, digit{}; // Left = 0, right = 1. Digit -1 is the support wrist.
    pose::V3 point{};
    float weight{1.f};
};
static_assert(sizeof(CrossGripGoal)==24);
static_assert(sizeof(pose::V3)==12);

struct CrossGripBaseline {
    uint64_t generation{};
    uint32_t engine_frame{}, fingers{};
    std::array<pose::V3,12> points{}; // Right digits, left digits, left wrist, right wrist.
};

struct CrossGripFrame {
    uint64_t generation{}, tick{};
    uint32_t engine_frame{}, count{};
    std::array<CrossGripGoal, 6> goals{};
};

using CrossGripPose = std::array<pose::Transform, cross_bones>;

inline pose::Transform grip_compose(const pose::Transform& a, const pose::Transform& b) {
    using namespace pose;
    return {unit(a.rotation*b.rotation), a.position+rotate(a.rotation,product(a.scale,b.position)), 0,
        product(a.scale,b.scale), 0};
}

inline void grip_component_pose(const CrossRig& rig, const pose::Transform* local, CrossGripPose& component) {
    for (size_t i=0; i<cross_bones; ++i) {
        const int parent=rig.parent[i];
        component[i]=parent<0 ? local[rig.index[i]] : grip_compose(component[parent],local[rig.index[i]]);
    }
}

inline pose::Q grip_arc(pose::V3 from, pose::V3 to, float degrees) {
    using namespace pose;
    const auto a=unit(from), b=unit(to);
    const auto axis=cross(a,b);
    const float sin_angle=length(axis);
    if (sin_angle<1e-5f) return {};
    const float angle=std::atan2(sin_angle,dot(a,b))/radians;
    return axis_angle(axis*(1.f/sin_angle),(std::min)(angle,degrees));
}

inline pose::V3 grip_pad(const pose::Transform& previous, const pose::Transform& last) {
    using namespace pose;
    const auto segment=last.position-previous.position;
    V3 direction{};
    float strongest=0;
    for (auto axis : axes) {
        const auto candidate=rotate(last.rotation,axis);
        const float along=dot(candidate,segment);
        if (std::abs(along)>strongest) {
            strongest=std::abs(along);
            direction=candidate*(along<0 ? -1.f : 1.f);
        }
    }
    return last.position+direction*(0.55f*length(segment));
}

inline CrossGripBaseline capture_grip_baseline(const CrossRig& rig, const pose::Transform* local,
    uint64_t generation, uint32_t engine_frame) {
    using namespace pose;
    CrossGripPose comp{};
    grip_component_pose(rig,local,comp);
    CrossGripBaseline sample{generation,engine_frame};
    for (int hand=0; hand<2; ++hand) {
        for (int digit=0; digit<5; ++digit) {
            const size_t slot=cross_first_finger+hand*15+digit*3+2;
            const int extra=digit ? rig.tip_index[hand*4+digit-1] : -1;
            const auto previous=extra>=0 ? comp[slot] : comp[slot-1];
            const auto last=extra>=0 ? grip_compose(comp[slot],local[extra]) : comp[slot];
            const float segment=length(last.position-previous.position);
            if (!(segment>=0.25f && segment<=6.f)) continue;
            const auto pad=grip_pad(previous,last);
            if (!finite(pad)) continue;
            const int point=(1-hand)*5+digit;
            sample.points[point]=pad;
            sample.fingers|=1u<<point;
        }
        sample.points[10+hand]=comp[hand==0?11:15].position;
    }
    return sample;
}

inline bool grip_solve_wrist(const CrossRig& rig, pose::Transform* local, CrossGripPose& comp,
    int hand, pose::V3 goal, float weight=1.f) {
    using namespace pose;
    const size_t upper=hand==0?9:13, elbow=upper+1, wrist=upper+2;
    const auto shoulder=comp[upper].position, old_elbow=comp[elbow].position, old_wrist=comp[wrist].position;
    const auto offset=goal-old_wrist;
    const float error=length(offset);
    if (!(error>0.05f && error<=12.f && weight>0.f)) return false;
    const float upper_len=length(old_elbow-shoulder), lower_len=length(old_wrist-old_elbow);
    const float reach=length(goal-shoulder);
    if (upper_len<1.f || lower_len<1.f || reach<=std::abs(upper_len-lower_len)+0.01f
        || reach>=upper_len+lower_len-0.01f) return false;
    const auto axis=unit(goal-shoulder);
    const auto towards_elbow=old_elbow-shoulder;
    const auto bend=unit(towards_elbow-axis*dot(towards_elbow,axis));
    if (length(bend)<0.5f) return false;
    const float along=(upper_len*upper_len-lower_len*lower_len+reach*reach)/(2.f*reach);
    const auto new_elbow=shoulder+axis*along+bend*std::sqrt((std::max)(0.f,upper_len*upper_len-along*along));
    const auto keep_hand_rotation=comp[wrist].rotation;
    auto& a=local[rig.index[upper]].rotation;
    auto& b=local[rig.index[elbow]].rotation;
    auto& c=local[rig.index[wrist]].rotation;
    const auto saved_a=a, saved_b=b, saved_c=c;

    const auto upper_rot=grip_arc(old_elbow-shoulder,new_elbow-shoulder,30.f)*comp[upper].rotation;
    a=unit(inverse(comp[rig.parent[upper]].rotation)*upper_rot);
    grip_component_pose(rig,local,comp);
    const auto elbow_rot=grip_arc(comp[wrist].position-comp[elbow].position,goal-comp[elbow].position,40.f)*comp[elbow].rotation;
    b=unit(inverse(comp[upper].rotation)*elbow_rot);
    c=unit(inverse(elbow_rot)*keep_hand_rotation);
    grip_component_pose(rig,local,comp);
    if (length(comp[wrist].position-goal)<(std::min)(error,1.5f)) {
        if (weight<1.f) {
            a=slerp(saved_a,a,weight); b=slerp(saved_b,b,weight); c=slerp(saved_c,c,weight);
            grip_component_pose(rig,local,comp);
        }
        return true;
    }
    a=saved_a; b=saved_b; c=saved_c;
    grip_component_pose(rig,local,comp);
    return false;
}

inline bool grip_solve_digit(const CrossRig& rig, pose::Transform* local, CrossGripPose& comp,
    int hand, int digit, pose::V3 goal, float weight=1.f) {
    using namespace pose;
    const size_t first=cross_first_finger+hand*15+digit*3;
    const int extra=digit ? rig.tip_index[hand*4+digit-1] : -1;
    const size_t start=first+(extra>=0?1:0);
    const size_t end=first+2;
    auto pad=[&] {
        return extra>=0 ? grip_pad(comp[end],grip_compose(comp[end],local[extra])) : grip_pad(comp[end-1],comp[end]);
    };
    const float error=length(goal-pad());
    if (!(error>0.06f && error<=3.5f && weight>0.f)) return false;
    const auto saved=std::array<Q,3>{local[rig.index[first]].rotation,local[rig.index[first+1]].rotation,local[rig.index[end]].rotation};
    const auto saved_extra=extra<0 ? Q{} : local[extra].rotation;
    for (int pass=0; pass<3; ++pass) {
        auto one_joint=[&](int bone,const Transform& joint,const Transform& parent) {
            const auto turn=grip_arc(pad()-joint.position,goal-joint.position,8.f);
            auto& rotation=local[bone].rotation;
            const auto adjusted=unit(inverse(parent.rotation)*turn*joint.rotation);
            const float before=length(goal-pad());
            const auto old=rotation;
            rotation=adjusted;
            grip_component_pose(rig,local,comp);
            if (!(length(goal-pad())<before)) {
                rotation=old;
                grip_component_pose(rig,local,comp);
            }
        };
        if (extra>=0) one_joint(extra,grip_compose(comp[end],local[extra]),comp[end]);
        for (size_t j=end+1; j>start; --j) {
            const size_t slot=j-1;
            one_joint(rig.index[slot],comp[slot],comp[rig.parent[slot]]);
        }
        if (length(goal-pad())<=0.12f) break;
    }
    const float remaining=length(goal-pad());
    if (remaining<error-0.04f) {
        if (weight<1.f) {
            for (size_t i=0; i<saved.size(); ++i) {
                auto& q=local[rig.index[first+i]].rotation;
                q=slerp(saved[i],q,weight);
            }
            if (extra>=0) local[extra].rotation=slerp(saved_extra,local[extra].rotation,weight);
            grip_component_pose(rig,local,comp);
        }
        return true;
    }
    for (size_t i=0; i<saved.size(); ++i) local[rig.index[first+i]].rotation=saved[i];
    if (extra>=0) local[extra].rotation=saved_extra;
    grip_component_pose(rig,local,comp);
    return false;
}

inline int apply_cross_grip(const CrossGripFrame& grip, const CrossRig& rig, pose::Transform* local, float freshness=1.f) {
    CrossGripPose comp{};
    grip_component_pose(rig,local,comp);
    int writes=0;
    // The arm changes every finger's component basis. Solve it before the digits.
    for (uint32_t i=0; i<grip.count; ++i) {
        const auto& goal=grip.goals[i];
        if (goal.digit==-1) writes+=grip_solve_wrist(rig,local,comp,goal.hand,goal.point,goal.weight*freshness);
    }
    for (uint32_t i=0; i<grip.count; ++i) {
        const auto& goal=grip.goals[i];
        if (goal.digit>=0) writes+=grip_solve_digit(rig,local,comp,goal.hand,goal.digit,goal.point,goal.weight*freshness);
    }
    return writes;
}
