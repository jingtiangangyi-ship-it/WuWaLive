#pragma once
// Single Source of Truth evaluator for Stage 1B manual pose keyframes, smooth
// correction spans, mirrored canonical conjugation, and per-hand magnet handoff.
#include "WuWaLiveTimelineEdit.hpp"
#include "WuWaLiveHandContact.hpp"

namespace wuwa_live_timeline {
using wuwa_live_pose::Q;
using wuwa_live_pose::Transform;
using wuwa_live_pose::V3;
using Skeleton512 = std::array<Transform, 512>;
using JointMap52 = std::array<int, kPoseJoints>;
using wuwa_live_pose::adjusted;
using wuwa_live_pose::angles;
using wuwa_live_pose::axes;
using wuwa_live_pose::axis_angle;
using wuwa_live_pose::euler;
using wuwa_live_pose::inverse;
using wuwa_live_pose::length;
using wuwa_live_pose::mirror;
using wuwa_live_pose::rotate;
using wuwa_live_pose::slerp;
using wuwa_live_pose::smooth_weight;
using wuwa_live_pose::unit;

inline float eval_span_envelope(const PoseSpan& sp, float time) noexcept {
    if (time < sp.tIn || time > sp.tOut) return 0.f;
    if (time >= sp.tStart && time <= sp.tEnd) return 1.f;
    if (time < sp.tStart) {
        const float denom = sp.tStart - sp.tIn;
        if (denom <= 1e-6f) return 1.f; // Clipped at song start: prioritize target at tStart.
        return smooth_weight((time - sp.tIn) / denom);
    }
    const float denom = sp.tOut - sp.tEnd;
    if (denom <= 1e-6f) return 1.f; // Clipped at song end: prioritize target at tEnd.
    return 1.f - smooth_weight((time - sp.tEnd) / denom);
}

inline float eval_interp_factor(Interp interp, float u, bool atRight) noexcept {
    switch (interp) {
    case Interp::Step:   return atRight ? 1.f : 0.f;
    case Interp::Linear: return std::clamp(u, 0.f, 1.f);
    case Interp::Smooth:
    default:             return smooth_weight(u);
    }
}

template<class KeyT>
struct KeyPair {
    const KeyT* left{};
    const KeyT* right{};
};

template<class KeyT>
inline KeyPair<KeyT> eval_key_pair(const std::vector<KeyT>& keys, float time) noexcept {
    KeyPair<KeyT> pair{};
    const KeyT* range = nullptr;
    for (const auto& k : keys) {
        if (!k.covers(time)) continue;
        if (!range || k.scope > range->scope ||
            (k.scope == range->scope && (k.lo > range->lo || (k.lo == range->lo && k.hi < range->hi)))) {
            range = &k;
            pair = {};
        }
        if (!k.same_range(*range)) continue;
        if (k.time <= time) pair.left = &k;
        else if (!pair.right) pair.right = &k;
    }
    if (!pair.left) pair.left = pair.right;
    if (!pair.right) pair.right = pair.left;
    return pair;
}

inline float eval_key_factor(Interp interp, const KeyEase& ease, float u, bool atRight) noexcept {
    if (interp == Interp::Smooth && ease.enabled) return ease.sample(u);
    return eval_interp_factor(interp, u, atRight);
}

// Evaluates a scalar pose channel (52..55) with scoped key isolation, Bezier easing,
// Clamp Hold inside scope/whole endpoints, and span layering (scoped keys take priority over spans).
inline float eval_scalar_channel(const PoseChannelTrack& tr, float time,
                                 float* outSpanWeight = nullptr, float* outManualWeight = nullptr) noexcept {
    float base = 0.f;
    float keyPresence = 0.f;
    const auto pair = eval_key_pair(tr.keys, time);
    if (pair.left) {
        if (pair.left == pair.right) {
            base = pair.left->value.x;
            keyPresence = std::abs(base) > 1e-5f ? 1.f : 0.f;
        } else {
            const auto& k0 = *pair.left;
            const auto& k1 = *pair.right;
            const float dt = k1.time - k0.time;
            const float u = dt > 1e-6f ? std::clamp((time - k0.time) / dt, 0.f, 1.f) : 1.f;
            const float f = eval_key_factor(k0.interp, k0.ease, u, time >= k1.time);
            base = k0.value.x + (k1.value.x - k0.value.x) * f;
            const float p0 = std::abs(k0.value.x) > 1e-5f ? 1.f : 0.f;
            const float p1 = std::abs(k1.value.x) > 1e-5f ? 1.f : 0.f;
            keyPresence = p0 + (p1 - p0) * f;
        }
    }
    const bool scopedKeyWins = pair.left && pair.left->scope != 0;
    float spanW = 0.f;
    float value = base;
    if (!scopedKeyWins) {
        for (const auto& sp : tr.spans) {
            if (time < sp.tIn || time > sp.tOut) continue;
            const float w = eval_span_envelope(sp, time);
            if (w > 0.f) {
                value = w >= 1.f - 1e-6f ? sp.target.x : (base + (sp.target.x - base) * w);
                spanW = w;
                break;
            }
        }
    }
    if (outSpanWeight) *outSpanWeight = spanW;
    if (outManualWeight) *outManualWeight = (std::max)(keyPresence, spanW);
    return std::isfinite(value) ? value : 0.f;
}

// Evaluates a joint rotation channel (0..51) using shortest-arc quaternion slerp
// (immune to +-179 deg Euler flips), scoped key isolation, Bezier easing, and span layering.
inline Q eval_joint_channel(const PoseChannelTrack& tr, float time,
                            float* outSpanWeight = nullptr, float* outManualWeight = nullptr) noexcept {
    Q qBase{0.f, 0.f, 0.f, 1.f};
    float keyPresence = 0.f;
    const auto pair = eval_key_pair(tr.keys, time);
    if (pair.left) {
        if (pair.left == pair.right) {
            qBase = euler(pair.left->value);
            keyPresence = adjusted(pair.left->value) ? 1.f : 0.f;
        } else {
            const auto& k0 = *pair.left;
            const auto& k1 = *pair.right;
            const float dt = k1.time - k0.time;
            const float u = dt > 1e-6f ? std::clamp((time - k0.time) / dt, 0.f, 1.f) : 1.f;
            const float f = eval_key_factor(k0.interp, k0.ease, u, time >= k1.time);
            qBase = slerp(euler(k0.value), euler(k1.value), f);
            const float p0 = adjusted(k0.value) ? 1.f : 0.f;
            const float p1 = adjusted(k1.value) ? 1.f : 0.f;
            keyPresence = p0 + (p1 - p0) * f;
        }
    }
    const bool scopedKeyWins = pair.left && pair.left->scope != 0;
    float spanW = 0.f;
    Q qOut = qBase;
    if (!scopedKeyWins) {
        for (const auto& sp : tr.spans) {
            if (time < sp.tIn || time > sp.tOut) continue;
            const float w = eval_span_envelope(sp, time);
            if (w > 0.f) {
                qOut = w >= 1.f - 1e-6f ? euler(sp.target) : slerp(qBase, euler(sp.target), w);
                spanW = w;
                break;
            }
        }
    }
    if (outSpanWeight) *outSpanWeight = spanW;
    if (outManualWeight) *outManualWeight = (std::max)(keyPresence, spanW);
    return unit(qOut);
}

struct EvaluatedPose {
    bool active{};
    std::array<Q, kPoseJoints> jointDelta{};
    std::array<bool, kPoseJoints> jointEdited{};
    V3 rootPos{};
    float rootYaw{};
    float handManualWeight[2]{};   // [0]=L arm, [1]=R arm manual override envelope [0,1]
    bool magnetEnabled[2]{true, true};

    float hand_magnet_allow(int handSide) const noexcept {
        if (handSide < 0 || handSide > 1) return 1.f;
        if (!magnetEnabled[handSide]) return 0.f;
        return std::clamp(1.f - handManualWeight[handSide], 0.f, 1.f);
    }
};

inline EvaluatedPose eval_actor_pose(const TimelineEdit* edit, int actorSlot, float time) noexcept {
    EvaluatedPose out{};
    if (!edit || actorSlot < 0 || actorSlot >= kMaxActors || !std::isfinite(time)) return out;
    const auto& actor = edit->actors[size_t(actorSlot)];
    out.magnetEnabled[0] = actor.magnetEnabled[0];
    out.magnetEnabled[1] = actor.magnetEnabled[1];
    if (!actor.poseEnabled) return out;

    for (int j = 0; j < kPoseJoints; ++j) {
        const auto& tr = actor.pose[size_t(j)];
        if (tr.empty()) continue;
        float manW = 0.f;
        const Q dq = eval_joint_channel(tr, time, nullptr, &manW);
        out.jointDelta[size_t(j)] = dq;
        out.jointEdited[size_t(j)] = true;
        if (wuwa_live_pose::rotated(dq)) out.active = true;
        // Manual magnet handoff weight: driven ONLY by upper arm, forearm, wrist (and clavicle) of each arm.
        // Head, spine, fingers, and legs never suppress hand contact magnet!
        if (j >= 6 && j <= 9) out.handManualWeight[0] = (std::max)(out.handManualWeight[0], manW);
        else if (j >= 10 && j <= 13) out.handManualWeight[1] = (std::max)(out.handManualWeight[1], manW);
    }
    if (!actor.pose[kChRootX].empty()) out.rootPos.x = eval_scalar_channel(actor.pose[kChRootX], time);
    if (!actor.pose[kChRootY].empty()) out.rootPos.y = eval_scalar_channel(actor.pose[kChRootY], time);
    if (!actor.pose[kChRootZ].empty()) out.rootPos.z = eval_scalar_channel(actor.pose[kChRootZ], time);
    if (!actor.pose[kChRootYaw].empty()) out.rootYaw = eval_scalar_channel(actor.pose[kChRootYaw], time);

    const float rootLen = length(out.rootPos);
    if (rootLen > kMaxRootPosCm && std::isfinite(rootLen)) {
        out.rootPos = out.rootPos * (kMaxRootPosCm / rootLen);
    }
    if (adjusted(out.rootPos) || std::abs(out.rootYaw) > 1e-5f) out.active = true;
    return out;
}

// Applies evaluated canonical-space pose offsets to an actor's local bone array.
// stageToComp = inverse(actorWorld.rotation) * stageBasis maps stage (+X front, -Y right, +Z up)
// into this actor's component space, keeping rootYaw strictly in-place around current root position.
inline void apply_pose_to_local(Transform* local, int count, const int* mapped,
                                const EvaluatedPose& ep, Q stageToComp) noexcept {
    if (!local || count <= 0 || !mapped || !ep.active) return;
    for (int j = 0; j < kPoseJoints; ++j) {
        if (!ep.jointEdited[size_t(j)]) continue;
        const int b = mapped[j];
        if (b >= 0 && b < count) {
            local[b].rotation = unit(local[b].rotation * ep.jointDelta[size_t(j)]);
        }
    }
    if (std::abs(ep.rootYaw) > 1e-5f) {
        const V3 zAxis = unit(rotate(stageToComp, axes[2]));
        if (length(zAxis) > 0.5f) {
            const Q qYaw = axis_angle(zAxis, ep.rootYaw);
            local[0].rotation = unit(qYaw * local[0].rotation);
        }
    }
    if (adjusted(ep.rootPos)) {
        local[0].position = local[0].position + rotate(stageToComp, ep.rootPos);
    }
}

// Mirror pairing across all 52 canonical pose joints (body 0..21 + fingers 22..51).
inline constexpr int mirror_joint_index(int j) noexcept {
    if (j < 0 || j >= kPoseJoints) return j;
    if (j < kBodyJoints) {
        const int p = wuwa_live_pose::pairs[size_t(j)];
        return p >= 0 ? p : j;
    }
    return j < kBodyJoints + 15 ? (j + 15) : (j - 15);
}

// Sagittal mirror plane normal matching WuWaLiveNativeBones.hpp::adjust/mirror_dance
// (RThigh - LThigh projected to XY).
inline V3 mirror_sagittal_normal(const Skeleton512& bind, const JointMap52& mapped) noexcept {
    V3 right = bind[size_t(mapped[18])].position - bind[size_t(mapped[14])].position;
    right.z = 0.f;
    right = unit(right);
    return length(right) > 0.5f ? right : V3{0.f, -1.f, 0.f};
}

// Exact mirror involution mapping a local joint delta between canonical and mirrored visual space:
// applying canonDelta on mirror_joint_index(visJoint) before mirror_dance yields visDelta on visJoint!
inline Q mirror_joint_delta(Q delta, int srcJoint, const Skeleton512& bind, const JointMap52& mapped) noexcept {
    if (srcJoint < 0 || srcJoint >= kPoseJoints) return delta;
    const int dstJoint = mirror_joint_index(srcJoint);
    const V3 right = mirror_sagittal_normal(bind, mapped);
    const Q srcRef = bind[size_t(mapped[size_t(srcJoint)])].rotation;
    const Q dstRef = bind[size_t(mapped[size_t(dstJoint)])].rotation;
    return mirror(delta, srcRef, dstRef, right);
}

inline V3 mirror_root_pos(V3 stagePos) noexcept {
    return {stagePos.x, -stagePos.y, stagePos.z};
}
inline float mirror_root_yaw(float yawDeg) noexcept {
    return -yawDeg;
}

// Exact mirror involution for a local-space contact offset vector attached to srcJoint.
inline V3 mirror_local_offset(V3 localOff, int srcJoint, const Transform* bind, int count, const int* mapped) noexcept {
    if (!bind || !mapped || srcJoint < 0 || srcJoint >= kPoseJoints) return localOff;
    const int dstJoint = mirror_joint_index(srcJoint);
    const int sb = mapped[srcJoint], db = mapped[dstJoint];
    const int lth = mapped[14], rth = mapped[18];
    if (sb < 0 || sb >= count || db < 0 || db >= count || lth < 0 || lth >= count || rth < 0 || rth >= count)
        return localOff;
    V3 right = bind[rth].position - bind[lth].position;
    right.z = 0.f;
    right = unit(right);
    if (length(right) <= 0.5f) right = V3{0.f, -1.f, 0.f};
    const V3 comp = rotate(bind[sb].rotation, localOff);
    const V3 refl = comp - right * (2.f * wuwa_live_pose::dot(comp, right));
    return rotate(inverse(bind[db].rotation), refl);
}

// Evaluate keyframed contact strength & offsets (falls back to static fields when c.keys is empty).
inline void eval_contact_params(const ContactLock& c, float time,
                                float& outStrength, V3& outSrcOff, V3& outTgtOff) noexcept {
    if (c.keys.empty() || !std::isfinite(time)) {
        outStrength = std::clamp(c.strength, 0.f, 1.f);
        outSrcOff = c.sourceLocalOffset;
        outTgtOff = c.targetOffset;
        return;
    }
    if (time <= c.keys.front().time) {
        const auto& k = c.keys.front();
        outStrength = std::clamp(k.strength, 0.f, 1.f);
        outSrcOff = k.sourceLocalOffset;
        outTgtOff = k.targetOffset;
        return;
    }
    if (time >= c.keys.back().time) {
        const auto& k = c.keys.back();
        outStrength = std::clamp(k.strength, 0.f, 1.f);
        outSrcOff = k.sourceLocalOffset;
        outTgtOff = k.targetOffset;
        return;
    }
    auto it = std::upper_bound(c.keys.begin(), c.keys.end(), time,
        [](float t, const ContactKey& k) { return t < k.time; });
    const auto& k1 = *it;
    const auto& k0 = *(it - 1);
    const float dt = k1.time - k0.time;
    const float u = dt > 1e-6f ? std::clamp((time - k0.time) / dt, 0.f, 1.f) : 1.f;
    const float f = eval_key_factor(k0.interp, k0.ease, u, time >= k1.time);
    outStrength = std::clamp(k0.strength + (k1.strength - k0.strength) * f, 0.f, 1.f);
    outSrcOff = k0.sourceLocalOffset + (k1.sourceLocalOffset - k0.sourceLocalOffset) * f;
    outTgtOff = k0.targetOffset + (k1.targetOffset - k0.targetOffset) * f;
}

// Contact Lock envelope weight at time (left-closed, right-open [start, end)).
// Compresses fadeIn/fadeOut proportionally if their sum exceeds (end - start).
inline float eval_contact_weight(const ContactLock& c, float time) noexcept {
    if (!c.enabled || !std::isfinite(time)) return 0.f;
    if (time < c.start || time >= c.end) return 0.f;
    float str = c.strength;
    V3 srcOff{}, tgtOff{};
    eval_contact_params(c, time, str, srcOff, tgtOff);
    if (str <= 0.f) return 0.f;
    const float span = c.end - c.start;
    if (span <= 1e-6f) return 0.f;
    float fi = (std::max)(0.f, c.fadeIn);
    float fo = (std::max)(0.f, c.fadeOut);
    if (fi + fo > span) {
        const float k = span / (fi + fo);
        fi *= k;
        fo *= k;
    }
    float w = 1.f;
    if (fi > 1e-6f && time < c.start + fi)
        w = (std::min)(w, smooth_weight((time - c.start) / fi));
    if (fo > 1e-6f && time > c.end - fo)
        w = (std::min)(w, smooth_weight((c.end - time) / fo));
    return std::clamp(w * str, 0.f, 1.f);
}

// Per-hand passive magnet suppression caused by active 1C contacts.
// Suppresses BOTH the source hand AND the target hand of any active hand contact,
// mapped into each actor's effective (mirrored-aware) hand side.
inline void compute_contact_hand_suppression(const TimelineEdit* edit, int actorCount,
                                             const bool* mirrored, const bool* isNative,
                                             float time, float outContactW[kMaxActors][2]) noexcept {
    for (int k = 0; k < kMaxActors; ++k) { outContactW[k][0] = 0.f; outContactW[k][1] = 0.f; }
    if (!edit || edit->contacts.empty() || actorCount <= 0) return;
    for (const auto& c : edit->contacts) {
        if (!c.enabled || c.sourceActor < 0 || c.sourceActor >= actorCount) continue;
        if (c.targetType == ContactTargetType::ActorAnchor) {
            if (c.targetActor < 0 || c.targetActor >= actorCount) continue;
            if (isNative && isNative[c.targetActor]) continue; // Native39 target contacts are disabled.
        }
        const float w = eval_contact_weight(c, time);
        if (w <= 1e-5f) continue;
        if (is_hand_limb(c.sourceLimb)) {
            const ContactLimb eff = (mirrored && mirrored[c.sourceActor]) ? mirror_contact_limb(c.sourceLimb) : c.sourceLimb;
            const int hs = eff == ContactLimb::LeftHand ? 0 : 1;
            outContactW[c.sourceActor][hs] = (std::max)(outContactW[c.sourceActor][hs], w);
        }
        if (c.targetType == ContactTargetType::ActorAnchor && is_palm_anchor(c.targetAnchor)) {
            const ContactAnchor eff = (mirrored && mirrored[c.targetActor]) ? mirror_contact_anchor(c.targetAnchor) : c.targetAnchor;
            const int hs = eff == ContactAnchor::LeftPalm ? 0 : 1;
            outContactW[c.targetActor][hs] = (std::max)(outContactW[c.targetActor][hs], w);
        }
    }
}

// Compute canonical bind-pose sole offset in ankle-local space (model-adaptive on model swap).
inline V3 compute_sole_local_offset(const Transform* bind, int count, const int* mapped, ContactLimb footLimb) noexcept {
    if (!bind || !mapped) return {};
    const int aj = footLimb == ContactLimb::LeftFoot ? 16 : 20;
    const int tj = footLimb == ContactLimb::LeftFoot ? 17 : 21;
    const int ab = mapped[aj], tb = mapped[tj];
    if (ab < 0 || ab >= count) return {};
    V3 soleComp{};
    if (tb >= 0 && tb < count) {
        const V3 aPos = bind[ab].position, tPos = bind[tb].position;
        soleComp = V3{0.5f * (aPos.x + tPos.x), 0.5f * (aPos.y + tPos.y), (std::min)(aPos.z, tPos.z)} - aPos;
    } else {
        soleComp = V3{0.f, 0.f, -8.f};
    }
    return rotate(inverse(bind[ab].rotation), soleComp);
}

// Compute canonical palm-center offset in wrist-local space (model-adaptive on model swap).
inline V3 compute_palm_local_offset(const Transform* worldOrBind, int count, const int* mapped, int handSide) noexcept {
    if (!worldOrBind || !mapped || handSide < 0 || handSide > 1) return {};
    const int wb = mapped[handSide == 0 ? 9 : 13];
    if (wb < 0 || wb >= count) return {};
    const V3 pvec = wuwa_live_hand_contact::compute_palm_vector(worldOrBind, count, mapped, handSide);
    return rotate(inverse(worldOrBind[wb].rotation), pvec);
}

enum class ContactStatus : uint8_t {
    Inactive = 0,
    Active,
    Unreachable,
    NativeTargetUnsupported,
    MissingBone,
    MissingActor
};

struct ContactDiag {
    uint32_t id{};
    ContactStatus status{ContactStatus::Inactive};
    float weight{};
    float residualCm{};
    bool unreachable{};
    V3 sourceStagePos{};
    V3 targetStagePos{};
};

// Rigid transform mapping an actor's component space into public stage space:
// p_stage = stageOrigin + rotate(stageRot, product(stageScale, p_comp))
struct ContactActorView {
    Transform* local{};          // mutable local bone array (only modified if solveActorMask includes this slot)
    Transform* compWorld{};      // component-space assembled world pose (kept in sync on solve)
    const Transform* bind{};     // component-space assembled bind pose (for pole fallback & sole/mirror)
    const short* parents{};      // parent bone indices [0..boneCount-1]
    const int* mapped{};         // 52-slot semantic joint map
    int boneCount{};
    bool valid{};                // actor has valid same-frame pose
    bool mirrored{};             // actor is currently mirrored
    bool isNative{};             // actor runs on Native39 route (FORBIDDEN as contact target!)
    V3 stageShift{};             // rotate(invOriginRot, actorWorld.pos - originWorld.pos)
    Q stageRot{};                // unit(invOriginRot * actorWorld.rotation)
    V3 stageScale{1.f, 1.f, 1.f};

    V3 to_stage_pos(V3 compPos) const noexcept {
        return stageShift + rotate(stageRot, wuwa_live_pose::product(stageScale, compPos));
    }
    Q to_stage_rot(Q compRot) const noexcept {
        return unit(stageRot * compRot);
    }
    V3 to_comp_pos(V3 stagePos) const noexcept {
        const V3 unrot = rotate(inverse(stageRot), stagePos - stageShift);
        const auto safeDiv = [](float a, float s) { return std::abs(s) > 1e-5f ? a / s : a; };
        return {safeDiv(unrot.x, stageScale.x), safeDiv(unrot.y, stageScale.y), safeDiv(unrot.z, stageScale.z)};
    }
    V3 to_stage_vec(V3 compVec) const noexcept {
        return rotate(stageRot, wuwa_live_pose::product(stageScale, compVec));
    }
};

inline void assemble_component_pose(const Transform* local, Transform* world, const short* parents, int count) noexcept {
    if (!local || !world || !parents || count <= 0) return;
    world[0] = local[0];
    for (int k = 1; k < count; ++k) {
        const int p = parents[k];
        if (p < 0 || p >= k) { world[k] = local[k]; continue; }
        const auto& parent = world[p];
        world[k].position = parent.position + rotate(parent.rotation, wuwa_live_pose::product(parent.scale, local[k].position));
        world[k].rotation = unit(parent.rotation * local[k].rotation);
        world[k].scale = wuwa_live_pose::product(parent.scale, local[k].scale);
    }
}

// Compute effective contact point in an actor's wrist/ankle local space for a limb + canonical user offset.
inline V3 resolve_source_contact_local(const ContactActorView& av, ContactLimb canonLimb, V3 canonUserOff, ContactLimb& effLimb) noexcept {
    effLimb = av.mirrored ? mirror_contact_limb(canonLimb) : canonLimb;
    V3 baseLocal{};
    if (is_hand_limb(effLimb)) {
        const int hs = effLimb == ContactLimb::LeftHand ? 0 : 1;
        baseLocal = compute_palm_local_offset(av.bind ? av.bind : av.compWorld, av.boneCount, av.mapped, hs);
    } else {
        baseLocal = compute_sole_local_offset(av.bind ? av.bind : av.compWorld, av.boneCount, av.mapped, effLimb);
    }
    const V3 userOff = (av.mirrored && av.bind)
        ? mirror_local_offset(canonUserOff, contact_limb_joint(canonLimb), av.bind, av.boneCount, av.mapped)
        : canonUserOff;
    return baseLocal + userOff;
}

// Compute effective target anchor position in public stage space.
inline bool resolve_target_stage_pos(const ContactLock& c, const ContactActorView* actors, int actorCount,
                                     V3& outStagePos, const V3* targetOffsetOverride = nullptr) noexcept {
    const V3 effTgtOff = targetOffsetOverride ? *targetOffsetOverride : c.targetOffset;
    if (c.targetType == ContactTargetType::StagePoint) {
        outStagePos = effTgtOff;
        return wuwa_live_pose::finite(outStagePos);
    }
    if (c.targetActor < 0 || c.targetActor >= actorCount) return false;
    const auto& tv = actors[c.targetActor];
    if (!tv.valid || !tv.compWorld || !tv.mapped) return false;
    const ContactAnchor effAnchor = tv.mirrored ? mirror_contact_anchor(c.targetAnchor) : c.targetAnchor;
    int aj = contact_anchor_joint(effAnchor);
    int ab = tv.mapped[aj];
    if (ab < 0 && effAnchor == ContactAnchor::Waist) { aj = 0; ab = tv.mapped[0]; }
    if (ab < 0 || ab >= tv.boneCount) return false;
    V3 baseLocal{};
    if (is_palm_anchor(effAnchor)) {
        const int hs = effAnchor == ContactAnchor::LeftPalm ? 0 : 1;
        baseLocal = compute_palm_local_offset(tv.bind ? tv.bind : tv.compWorld, tv.boneCount, tv.mapped, hs);
    }
    const V3 userOff = (tv.mirrored && tv.bind)
        ? mirror_local_offset(effTgtOff, contact_anchor_joint(c.targetAnchor), tv.bind, tv.boneCount, tv.mapped)
        : effTgtOff;
    const V3 compPos = tv.compWorld[ab].position + rotate(tv.compWorld[ab].rotation, baseLocal + userOff);
    outStagePos = tv.to_stage_pos(compPos);
    return wuwa_live_pose::finite(outStagePos);
}

// Single Source of Truth Stage 1C Contact Lock solver.
// Solves all active contacts in strict topological limb-dependency order (independent of UE callback order),
// strictly disables Native39 targets without borrowing stale frames, preserves bone lengths & wrist/ankle orientations.
inline void solve_stage_contacts(const TimelineEdit* edit, float time,
                                 ContactActorView* actors, int actorCount,
                                 std::vector<ContactDiag>* outDiags = nullptr,
                                 bool applyIk = true) {
    if (outDiags) outDiags->clear();
    if (!edit || edit->contacts.empty() || !actors || actorCount <= 0) return;

    struct ActiveItem {
        const ContactLock* c;
        float w;
        int srcNode;
        int depNode;
        bool solvable;
        ContactDiag diag;
    };
    std::vector<ActiveItem> items;
    items.reserve(edit->contacts.size());

    for (const auto& c : edit->contacts) {
        ActiveItem it{};
        it.c = &c;
        it.diag.id = c.id;
        it.w = eval_contact_weight(c, time);
        it.diag.weight = it.w;
        it.srcNode = (c.sourceActor >= 0 && c.sourceActor < actorCount) ? (c.sourceActor * 4 + int(c.sourceLimb)) : -1;
        it.depNode = TimelineEdit::contact_dep_node(c);

        if (c.sourceActor < 0 || c.sourceActor >= actorCount) {
            it.diag.status = ContactStatus::MissingActor;
            items.push_back(it);
            continue;
        }
        const auto& sv = actors[c.sourceActor];
        if (!sv.valid || !sv.compWorld || !sv.mapped) {
            it.diag.status = ContactStatus::MissingActor;
            items.push_back(it);
            continue;
        }
        if (c.targetType == ContactTargetType::ActorAnchor) {
            if (c.targetActor < 0 || c.targetActor >= actorCount) {
                it.diag.status = ContactStatus::MissingActor;
                items.push_back(it);
                continue;
            }
            if (actors[c.targetActor].isNative) {
                it.diag.status = ContactStatus::NativeTargetUnsupported;
                items.push_back(it);
                continue;
            }
            if (!actors[c.targetActor].valid || !actors[c.targetActor].compWorld || !actors[c.targetActor].mapped) {
                it.diag.status = ContactStatus::MissingActor;
                items.push_back(it);
                continue;
            }
        }

        float effStr = c.strength;
        V3 effSrcOff = c.sourceLocalOffset;
        V3 effTgtOff = c.targetOffset;
        eval_contact_params(c, time, effStr, effSrcOff, effTgtOff);

        ContactLimb effLimb{};
        const V3 srcLocal = resolve_source_contact_local(sv, c.sourceLimb, effSrcOff, effLimb);
        const int endJoint = contact_limb_joint(effLimb);
        const int endBone = sv.mapped[endJoint];
        const int upBone = sv.mapped[endJoint - 2];
        const int foBone = sv.mapped[endJoint - 1];
        if (endBone < 0 || endBone >= sv.boneCount || upBone < 0 || upBone >= sv.boneCount || foBone < 0 || foBone >= sv.boneCount) {
            it.diag.status = ContactStatus::MissingBone;
            items.push_back(it);
            continue;
        }
        V3 tgtStage{};
        if (!resolve_target_stage_pos(c, actors, actorCount, tgtStage, &effTgtOff)) {
            it.diag.status = ContactStatus::MissingBone;
            items.push_back(it);
            continue;
        }
        const V3 srcComp = sv.compWorld[endBone].position + rotate(sv.compWorld[endBone].rotation, srcLocal);
        it.diag.sourceStagePos = sv.to_stage_pos(srcComp);
        it.diag.targetStagePos = tgtStage;
        it.diag.residualCm = length(it.diag.sourceStagePos - tgtStage);

        if (it.w <= 1e-4f) {
            it.diag.status = ContactStatus::Inactive;
            items.push_back(it);
            continue;
        }
        it.solvable = true;
        it.diag.status = ContactStatus::Active;
        items.push_back(it);
    }

    // Kahn's topological sort over solvable active items (solve dependency targets before sources).
    std::vector<size_t> order;
    order.reserve(items.size());
    std::vector<uint8_t> done(items.size(), 0);
    for (size_t step = 0; step < items.size(); ++step) {
        size_t best = items.size();
        for (size_t i = 0; i < items.size(); ++i) {
            if (done[i] || !items[i].solvable) continue;
            bool blocked = false;
            if (items[i].depNode >= 0) {
                for (size_t j = 0; j < items.size(); ++j) {
                    if (!done[j] && items[j].solvable && items[j].srcNode == items[i].depNode) {
                        blocked = true;
                        break;
                    }
                }
            }
            if (!blocked && (best == items.size() || items[i].c->id < items[best].c->id)) best = i;
        }
        if (best == items.size()) break;
        done[best] = 1;
        order.push_back(best);
    }

    for (const size_t idx : order) {
        auto& it = items[idx];
        const auto& c = *it.c;
        auto& sv = actors[c.sourceActor];

        float effStr = c.strength;
        V3 effSrcOff = c.sourceLocalOffset;
        V3 effTgtOff = c.targetOffset;
        eval_contact_params(c, time, effStr, effSrcOff, effTgtOff);

        // Re-resolve target stage position AFTER upstream dependencies have been solved!
        V3 tgtStage{};
        if (!resolve_target_stage_pos(c, actors, actorCount, tgtStage, &effTgtOff)) {
            it.diag.status = ContactStatus::MissingBone;
            continue;
        }
        it.diag.targetStagePos = tgtStage;

        ContactLimb effLimb{};
        const V3 srcLocal = resolve_source_contact_local(sv, c.sourceLimb, effSrcOff, effLimb);
        const int endJoint = contact_limb_joint(effLimb);
        const int endBone = sv.mapped[endJoint];
        const int foBone = sv.mapped[endJoint - 1];
        const int upBone = sv.mapped[endJoint - 2];
        const int clBone = is_hand_limb(effLimb) ? sv.mapped[endJoint - 3] : -1;

        if (applyIk && sv.local && sv.parents) {
            // Convert target point minus rotated source contact offset to wrist/ankle goal in component space.
            const V3 tgtComp = sv.to_comp_pos(tgtStage);
            const V3 endGoalComp = tgtComp - rotate(sv.compWorld[endBone].rotation, srcLocal);

            // Compute bind-pose bend-plane pole hint rotated into current upper-limb parent frame.
            V3 bindPole{};
            const V3* bindPolePtr = nullptr;
            if (sv.bind && sv.parents[upBone] >= 0) {
                const int upParent = sv.parents[upBone];
                const V3 bu = sv.bind[foBone].position - sv.bind[upBone].position;
                const V3 bfull = sv.bind[endBone].position - sv.bind[upBone].position;
                V3 bp = bu - bfull * (wuwa_live_pose::dot(bu, bfull) / (std::max)(wuwa_live_pose::dot(bfull, bfull), 1e-4f));
                if (length(bp) > 1e-3f) {
                    const Q relParent = unit(sv.compWorld[upParent].rotation * inverse(sv.bind[upParent].rotation));
                    bindPole = rotate(relParent, unit(bp));
                    bindPolePtr = &bindPole;
                }
            }

            wuwa_live_hand_contact::Config cfg{};
            cfg.clav_max_deg = is_hand_limb(effLimb) ? 14.f : 0.f;
            cfg.max_swing_deg = 175.f;
            cfg.reach_ratio = 0.999f;

            bool unreach = false;
            float resComp = 0.f;
            wuwa_live_hand_contact::solve_two_bone_limb_ik(
                sv.local, sv.compWorld, sv.parents,
                clBone, upBone, foBone, endBone,
                endGoalComp, it.w, cfg, bindPolePtr, &unreach, &resComp);

            // Re-assemble component world pose so finger bones and downstream targets see exact updated transforms.
            assemble_component_pose(sv.local, sv.compWorld, sv.parents, sv.boneCount);
            it.diag.unreachable = unreach;
        }

        const V3 finalSrcComp = sv.compWorld[endBone].position + rotate(sv.compWorld[endBone].rotation, srcLocal);
        it.diag.sourceStagePos = sv.to_stage_pos(finalSrcComp);
        it.diag.residualCm = length(it.diag.sourceStagePos - tgtStage);
        if (!applyIk) {
            // Check reachability diagnostically even when applyIk==false (live pose already solved on game thread).
            const float l1 = length(sv.compWorld[foBone].position - sv.compWorld[upBone].position);
            const float l2 = length(sv.compWorld[endBone].position - sv.compWorld[foBone].position);
            const V3 tgtComp = sv.to_comp_pos(tgtStage);
            const V3 endGoalComp = tgtComp - rotate(sv.compWorld[endBone].rotation, srcLocal);
            it.diag.unreachable = length(endGoalComp - sv.compWorld[upBone].position) > (l1 + l2) * 0.999f + 0.2f;
        }
        it.diag.status = it.diag.unreachable ? ContactStatus::Unreachable : ContactStatus::Active;
    }

    if (outDiags) {
        outDiags->reserve(items.size());
        for (const auto& it : items) outDiags->push_back(it.diag);
    }
}

// =============================================================================
// Stage 2A: Single Source of Truth 180-Channel Face & Gaze Evaluator
// Shared identically by WuWaLiveBridge (case 46/47) and StageViewport 3D preview.
// =============================================================================

inline float eval_face_span_envelope(const FaceSpan& sp, float time) noexcept {
    if (time < sp.tIn || time > sp.tOut) return 0.f;
    if (time >= sp.tStart && time <= sp.tEnd) return 1.f;
    if (time < sp.tStart) {
        const float denom = sp.tStart - sp.tIn;
        if (denom <= 1e-6f) return 1.f;
        return smooth_weight((time - sp.tIn) / denom);
    }
    const float denom = sp.tOut - sp.tEnd;
    if (denom <= 1e-6f) return 1.f;
    return 1.f - smooth_weight((time - sp.tEnd) / denom);
}

inline float apply_face_mode(float baseVal, FaceMode mode, float value, float alpha) noexcept {
    const float v = std::clamp(value, 0.f, 1.f);
    if (mode == FaceMode::Override) {
        const float a = std::clamp(alpha, 0.f, 1.f);
        return std::clamp(baseVal + (v - baseVal) * a, 0.f, 1.f);
    }
    return std::clamp(baseVal + v, 0.f, 1.f);
}

// Convert wuwa_live_face::Editor sentinel weight (0 = follow song, -1 = explicit Override 0, >0 = value)
// into explicit TimelineEdit semantics per spec 4.2.2.
inline void convert_editor_face_weight(float editorWeight, FaceMode defaultMode, float defaultAlpha,
                                       bool& outClear, FaceMode& outMode, float& outValue, float& outAlpha) noexcept {
    if (!std::isfinite(editorWeight) || editorWeight == 0.f) {
        outClear = true;
        outMode = defaultMode;
        outValue = 0.f;
        outAlpha = std::clamp(defaultAlpha, 0.f, 1.f);
        return;
    }
    outClear = false;
    if (editorWeight < 0.f) {
        outMode = FaceMode::Override;
        outValue = 0.f;
        outAlpha = 1.f;
        return;
    }
    outMode = defaultMode;
    outValue = std::clamp(editorWeight, 0.f, 1.f);
    outAlpha = std::clamp(defaultAlpha, 0.f, 1.f);
}

// Evaluate a single face channel (0..179) over baseVal:
// - Scoped key isolation + Bezier easing + Clamp Hold inside scope/whole endpoints
// - Same-mode interpolation on value/alpha; cross-mode evaluates each endpoint against baseVal then blends by f (Step hard-cuts)
// - Scoped keys (scope != 0) take priority over FaceSpan; FaceSpan layers smoothly over whole-song keys/base
inline float eval_face_channel(const FaceChannelTrack& tr, float time, float baseVal,
                               bool* outHasEdit = nullptr, bool* outExplicitOverride = nullptr,
                               float* outActiveAdditiveVal = nullptr) noexcept {
    const float b = std::clamp(baseVal, 0.f, 1.f);
    bool hasEdit = false;
    bool hasOverride = false;
    float activeAddVal = 0.f;
    float cur = b;

    const auto pair = eval_key_pair(tr.keys, time);
    if (pair.left) {
        hasEdit = true;
        if (pair.left == pair.right) {
            const auto& k = *pair.left;
            cur = apply_face_mode(b, k.mode, k.value, k.overrideAlpha);
            if (k.mode == FaceMode::Override && k.overrideAlpha > 1e-4f) hasOverride = true;
            else if (k.mode == FaceMode::Additive) activeAddVal = (std::max)(activeAddVal, k.value);
        } else {
            const auto& k0 = *pair.left;
            const auto& k1 = *pair.right;
            const float dt = k1.time - k0.time;
            const float u = dt > 1e-6f ? std::clamp((time - k0.time) / dt, 0.f, 1.f) : 1.f;
            const float f = eval_key_factor(k0.interp, k0.ease, u, time >= k1.time);
            if (k0.mode == k1.mode) {
                const float v = k0.value + (k1.value - k0.value) * f;
                const float a = k0.overrideAlpha + (k1.overrideAlpha - k0.overrideAlpha) * f;
                cur = apply_face_mode(b, k0.mode, v, a);
                if (k0.mode == FaceMode::Override && a > 1e-4f) hasOverride = true;
                else if (k0.mode == FaceMode::Additive) activeAddVal = (std::max)(activeAddVal, v);
            } else {
                const float v0 = apply_face_mode(b, k0.mode, k0.value, k0.overrideAlpha);
                const float v1 = apply_face_mode(b, k1.mode, k1.value, k1.overrideAlpha);
                cur = std::clamp(v0 + (v1 - v0) * f, 0.f, 1.f);
                const float ovrW = (k0.mode == FaceMode::Override ? (1.f - f) * k0.overrideAlpha : 0.f) +
                                   (k1.mode == FaceMode::Override ? f * k1.overrideAlpha : 0.f);
                if (ovrW > 1e-4f) hasOverride = true;
                const float addW = (k0.mode == FaceMode::Additive ? (1.f - f) * k0.value : 0.f) +
                                   (k1.mode == FaceMode::Additive ? f * k1.value : 0.f);
                activeAddVal = (std::max)(activeAddVal, addW);
            }
        }
    }

    const bool scopedKeyWins = pair.left && pair.left->scope != 0;
    if (!scopedKeyWins) {
        for (const auto& sp : tr.spans) {
            if (time < sp.tIn || time > sp.tOut) continue;
            const float w = eval_face_span_envelope(sp, time);
            if (w > 1e-5f) {
                hasEdit = true;
                const float goal = apply_face_mode(cur, sp.mode, sp.target, sp.overrideAlpha);
                cur = std::clamp(cur + (goal - cur) * w, 0.f, 1.f);
                if (sp.mode == FaceMode::Override && sp.overrideAlpha * w > 1e-4f) hasOverride = true;
                else if (sp.mode == FaceMode::Additive) activeAddVal = (std::max)(activeAddVal, sp.target * w);
                break;
            }
        }
    }

    if (outHasEdit) *outHasEdit = hasEdit;
    if (outExplicitOverride) *outExplicitOverride = hasOverride;
    if (outActiveAdditiveVal) *outActiveAdditiveVal = activeAddVal;
    return std::isfinite(cur) ? std::clamp(cur, 0.f, 1.f) : 0.f;
}

// Inspect the user-authored face edit state at time for editor UI synchronization
// (returns wuwa_live_pose::FaceWeights sentinel: 0 = unedited, -1 = explicit Override 0, >0 = target value).
inline float eval_face_channel_editor_sentinel(const FaceChannelTrack& tr, float time) noexcept {
    const auto pair = eval_key_pair(tr.keys, time);
    auto evalPair = [&]() -> float {
        if (!pair.left) return 0.f;
        auto sentinelOf = [](const FaceKey& k) -> float {
            if (k.value > 1e-4f) return k.value;
            return k.mode == FaceMode::Override ? -1.f : 0.f;
        };
        if (pair.left == pair.right) return sentinelOf(*pair.left);
        const auto& k0 = *pair.left;
        const auto& k1 = *pair.right;
        const float dt = k1.time - k0.time;
        const float u = dt > 1e-6f ? std::clamp((time - k0.time) / dt, 0.f, 1.f) : 1.f;
        const float f = eval_key_factor(k0.interp, k0.ease, u, time >= k1.time);
        const float v = k0.value + (k1.value - k0.value) * f;
        if (v > 1e-4f) return v;
        const bool anyOvr = (k0.mode == FaceMode::Override && (1.f - f) > 1e-4f) ||
                            (k1.mode == FaceMode::Override && f > 1e-4f);
        return anyOvr ? -1.f : 0.f;
    };
    if (pair.left && pair.left->scope != 0) return evalPair();
    for (const auto& sp : tr.spans) {
        if (time < sp.tIn || time > sp.tOut) continue;
        const float w = eval_face_span_envelope(sp, time);
        if (w > 1e-4f) {
            if (sp.target > 1e-4f) return sp.target;
            return sp.mode == FaceMode::Override ? -1.f : 0.f;
        }
    }
    return evalPair();
}

// Decode any dance Clip's base facial weights into canonical 180 channels at `time`:
// 1) 180-channel v2 clip: exact parity with Clip::face_word_v2 (incl. 0.28s intro/outro fade & gaze)
// 2) Legacy 12-channel clip: exact 12->180 decode matching WuWaLiveStudio.cs::DanceExpression so adding
//    a timeline expression edit NEVER zeroes out the original song's 12-channel smile/blink/vowels!
// 3) Empty/no-face clip: all zeros.
template<class ClipT>
inline void eval_clip_base_face_180(const ClipT* clip, int side, float time, bool assistGaze,
                                    std::array<float, kFaceChannels>& outBase,
                                    bool* outUsingAssistGaze = nullptr) noexcept {
    outBase.fill(0.f);
    if (outUsingAssistGaze) *outUsingAssistGaze = false;
    if (!clip || side < 0 || side > 1 || clip->frames <= 0) return;
    const float clampedTime = std::clamp(time, 0.f, clip->duration());
    const auto t = clip->sample(clampedTime);
    const float fade = smooth_weight(clampedTime / .28f) * smooth_weight((clip->duration() - clampedTime) / .28f);

    if (clip->has_faces_v2()) {
        const size_t nCh = clip->v2_ch_ids.size();
        const bool hasGazeArr = !clip->gaze[side].empty();
        const bool authoredG = (clip->authored_gaze & (1 << side)) != 0;
        const bool assistOnly = hasGazeArr && !authoredG && assistGaze;
        if (outUsingAssistGaze) *outUsingAssistGaze = assistOnly;
        for (int cid = 0; cid < kFaceChannels; ++cid) {
            if (cid >= 18 && cid <= 21 && hasGazeArr) {
                if (assistGaze || authoredG) {
                    const int axis = cid - 18;
                    const float v = (clip->gaze[side][t.i][axis] * (1.f - t.a) +
                                     clip->gaze[side][t.j][axis] * t.a) / 255.f;
                    outBase[size_t(cid)] = std::clamp(v * fade, 0.f, 1.f);
                }
                continue;
            }
            const int slot = clip->v2_slot[size_t(cid)];
            if (slot < 0 || size_t(slot) >= nCh) continue;
            const size_t baseI = (size_t(t.i) * 2 + size_t(side)) * nCh + size_t(slot);
            const size_t baseJ = (size_t(t.j) * 2 + size_t(side)) * nCh + size_t(slot);
            if (baseI >= clip->faces_v2.size() || baseJ >= clip->faces_v2.size()) continue;
            const float v = (clip->faces_v2[baseI] * (1.f - t.a) + clip->faces_v2[baseJ] * t.a) / 255.f;
            outBase[size_t(cid)] = std::clamp(v * fade, 0.f, 1.f);
        }
        return;
    }

    if (!clip->faces.empty()) {
        const size_t need = (size_t((std::max)(t.i, t.j)) + 1u) * 24u;
        if (clip->faces.size() < need) return;
        float w[12]{};
        for (int c = 0; c < 12; ++c) {
            const int idx = side * 12 + c;
            const float raw = (clip->faces[size_t(t.i) * 24u + size_t(idx)] * (1.f - t.a) +
                               clip->faces[size_t(t.j) * 24u + size_t(idx)] * t.a) / 255.f;
            w[c] = std::clamp(raw * fade, 0.f, 1.f);
        }
        // Match WuWaLiveStudio.cs::DanceExpression readability lift for non-eyelid legacy channels.
        for (int j = 2; j < 12; ++j)
            w[j] = std::clamp(w[j] + w[j] * (1.f - w[j]) * 0.15f, 0.f, 1.f);

        // Exact 12 -> 180 channel index mapping verified against WuWaLiveDetails.hpp::expressions[180]:
        // E_Close=6, E_Close_L=7, E_Close_R=8, M_Smile_L=1, M_Smile_R=2, B_Anger=13,
        // B_Up_Add=46, B_Down_Add=33, A=24, I=71, U=178, E=54, O=99, E_Stare=68, Pupil_Scale=22.
        outBase[6]   = (std::min)(w[0], w[1]);
        outBase[7]   = w[0];
        outBase[8]   = w[1];
        outBase[1]   = w[2];
        outBase[2]   = w[2];
        outBase[13]  = w[3];
        outBase[46]  = (std::max)(w[4], w[11] * 0.5f);
        outBase[33]  = w[5];
        outBase[24]  = w[6];
        outBase[71]  = w[7];
        outBase[178] = w[8];
        outBase[54]  = w[9];
        outBase[99]  = w[10];
        outBase[68]  = w[11];
        outBase[22]  = (std::min)(0.35f, w[11] * 0.35f);
    }
}

template<class ClipT>
inline bool actor_uses_face_v2(const ClipT* clip, const TimelineEdit* edit, int actorSlot) noexcept {
    if (clip && clip->has_faces_v2()) return true;
    return edit && edit->has_actor_face_edits(actorSlot);
}

// Single Source of Truth 180-channel face evaluator for both Bridge (case 46) and StageViewport 3D preview.
template<class ClipT>
inline void eval_actor_face_180(const ClipT* clip, int clipSide, int actorSlot, float time,
                                const TimelineEdit* edit, bool assistGaze,
                                std::array<float, kFaceChannels>& outFinal) noexcept {
    bool usingAssistGaze = false;
    eval_clip_base_face_180(clip, clipSide, time, assistGaze, outFinal, &usingAssistGaze);
    if (!edit || actorSlot < 0 || actorSlot >= kMaxActors) return;
    const auto& actor = edit->actors[size_t(actorSlot)];
    if (!actor.faceEnabled) return;

    // Gaze priority (spec 4.2.2): if the user explicitly edits cid 18..21 (non-zero Additive or any Override)
    // or separate eye gaze 116..123, suppress automatic assistGaze on 18..21 so assistGaze never fights user gaze.
    if (usingAssistGaze) {
        bool userControlsGaze = false;
        auto checkGazeCh = [&](int ch) {
            const auto& tr = actor.face[size_t(ch)];
            if (tr.empty()) return;
            bool hasE = false, hasOvr = false;
            float addV = 0.f;
            eval_face_channel(tr, time, 0.f, &hasE, &hasOvr, &addV);
            if (hasOvr || addV > 1e-4f) userControlsGaze = true;
        };
        for (int ch = 18; ch <= 21 && !userControlsGaze; ++ch) checkGazeCh(ch);
        for (int ch = 116; ch <= 123 && !userControlsGaze; ++ch) checkGazeCh(ch);
        if (userControlsGaze) {
            for (int ch = 18; ch <= 21; ++ch) outFinal[size_t(ch)] = 0.f;
        }
    }

    for (int ch = 0; ch < kFaceChannels; ++ch) {
        const auto& tr = actor.face[size_t(ch)];
        if (tr.empty()) continue;
        outFinal[size_t(ch)] = eval_face_channel(tr, time, outFinal[size_t(ch)]);
    }
}

inline void pack_face_words_v2(const std::array<float, kFaceChannels>& weights, std::array<int, 45>& outWords) noexcept {
    for (int w = 0; w < 45; ++w) {
        unsigned packed = 0;
        for (int j = 0; j < 4; ++j) {
            const int cid = 4 * w + j;
            if (cid >= kFaceChannels) break;
            const float v = std::clamp(weights[size_t(cid)], 0.f, 1.f);
            packed |= unsigned(v * 255.f + 0.5f) << (8 * j);
        }
        outWords[size_t(w)] = static_cast<int>(packed);
    }
}

// ============================================================================
// Stage 2A-r2: Single Source of Truth 5-axis Tongue Evaluator
// ============================================================================
inline float eval_tongue_span_envelope(const TongueSpan& sp, float time) noexcept {
    if (time < sp.tIn || time > sp.tOut) return 0.f;
    if (time >= sp.tStart && time <= sp.tEnd) return 1.f;
    if (time < sp.tStart) {
        const float denom = sp.tStart - sp.tIn;
        if (denom <= 1e-6f) return 1.f;
        return smooth_weight((time - sp.tIn) / denom);
    }
    const float denom = sp.tOut - sp.tEnd;
    if (denom <= 1e-6f) return 1.f;
    return 1.f - smooth_weight((time - sp.tEnd) / denom);
}

inline float eval_tongue_channel(const TongueChannelTrack& tr, int ch, float time) noexcept {
    float val = 0.f;
    const auto pair = eval_key_pair(tr.keys, time);
    if (pair.left) {
        if (pair.left == pair.right) {
            val = pair.left->value;
        } else {
            const auto& k0 = *pair.left;
            const auto& k1 = *pair.right;
            const float dt = k1.time - k0.time;
            const float u = dt > 1e-6f ? std::clamp((time - k0.time) / dt, 0.f, 1.f) : 1.f;
            const float f = eval_key_factor(k0.interp, k0.ease, u, time >= k1.time);
            val = k0.value + (k1.value - k0.value) * f;
        }
    }
    const bool scopedKeyWins = pair.left && pair.left->scope != 0;
    if (!scopedKeyWins) {
        for (const auto& sp : tr.spans) {
            if (time < sp.tIn || time > sp.tOut) continue;
            const float w = eval_tongue_span_envelope(sp, time);
            if (w > 0.f) val = val * (1.f - w) + sp.target * w;
        }
    }
    return clamp_tongue_value(ch, val);
}

inline bool eval_actor_tongue(const TimelineEdit* edit, int actorSlot, float time,
                              std::array<int, kTongueChannels>& outTongue) noexcept {
    outTongue = {};
    if (!edit || actorSlot < 0 || actorSlot >= kMaxActors) return false;
    const auto& actor = edit->actors[size_t(actorSlot)];
    if (!actor.faceEnabled || !actor.has_tongue_keys_or_spans()) return false;
    const int reach = int(std::lround(eval_tongue_channel(actor.tongue[0], 0, time)));
    if (reach <= 0) return false;
    outTongue[0] = std::clamp(reach, 0, 100);
    for (int ch = 1; ch < kTongueChannels; ++ch) {
        outTongue[size_t(ch)] = std::clamp(
            int(std::lround(eval_tongue_channel(actor.tongue[size_t(ch)], ch, time))), -100, 100);
    }
    return true;
}

// ============================================================================
// Stage 2B: Single Source of Truth Stage Camera Evaluator
// ============================================================================
// Stage coordinate convention (aligned with WuWaLiveDance::view_v4, VmdCamera::to_stage,
// and StageViewport::to_stage):
//   +X = stage front (default character facing), -Y = viewer screen right, +Z = stage up (floor z=0).
//   yaw = 0 deg looks along +X; front audience view looking from +X toward stage looks along -X => yaw = 180 deg.
//   roll matches UE LH out7[5] sign (+roll tilts right side of frame down).
//   hfov is horizontal FOV in degrees clamped to [16, 120].
struct StageCameraPose {
    V3 eye{300.f, 0.f, 125.f};
    V3 dir{-1.f, 0.f, 0.f};
    float pitch{};
    float yaw{180.f};
    float roll{};
    float hfov{60.f};
    float focusDist{300.f};
};

struct CameraEvalResult {
    bool active{};
    bool fullAbsolute{};
    float blendWeight{};
    StageCameraPose pose{};
};

inline constexpr float kCamDeg2Rad = 0.01745329251994329577f;
inline constexpr float kCamRad2Deg = 57.2957795130823208768f;

inline V3 stage_dir_from_angles(float pitchDeg, float yawDeg) noexcept {
    const float p = std::clamp(pitchDeg, -89.f, 89.f) * kCamDeg2Rad;
    const float y = yawDeg * kCamDeg2Rad;
    const float cp = std::cos(p);
    return unit(V3{cp * std::cos(y), cp * std::sin(y), std::sin(p)});
}

inline void stage_angles_from_dir(const V3& dirIn, float& outPitchDeg, float& outYawDeg) noexcept {
    const V3 d = length(dirIn) > 1e-6f ? unit(dirIn) : V3{-1.f, 0.f, 0.f};
    outPitchDeg = std::clamp(std::atan2(d.z, std::hypot(d.x, d.y)) * kCamRad2Deg, -89.f, 89.f);
    outYawDeg = std::remainder(std::atan2(d.y, d.x) * kCamRad2Deg, 360.f);
}

inline StageCameraPose world_pose7_to_stage_camera(const float pose7[7],
                                                   double ox, double oy, double oz,
                                                   const Q& stageQ, float focusDist = 260.f) noexcept {
    StageCameraPose sc{};
    const Q invStage = inverse(stageQ);
    const V3 relPos{float(double(pose7[0]) - ox), float(double(pose7[1]) - oy), float(double(pose7[2]) - oz)};
    sc.eye = rotate(invStage, relPos);
    const V3 wDir = stage_dir_from_angles(pose7[3], pose7[4]);
    sc.dir = unit(rotate(invStage, wDir));
    stage_angles_from_dir(sc.dir, sc.pitch, sc.yaw);
    sc.roll = std::clamp(std::remainder(pose7[5], 360.f), -180.f, 180.f);
    sc.hfov = std::clamp(pose7[6], 16.f, 120.f);
    sc.focusDist = std::clamp(focusDist, kMinCameraAbsDistance, 8000.f);
    return sc;
}

inline void stage_camera_to_world_pose7(const StageCameraPose& sc,
                                        double ox, double oy, double oz,
                                        const Q& stageQ, float out7[7]) noexcept {
    const V3 wRel = rotate(stageQ, sc.eye);
    const V3 wDir = unit(rotate(stageQ, sc.dir));
    out7[0] = float(ox + double(wRel.x));
    out7[1] = float(oy + double(wRel.y));
    out7[2] = float(oz + double(wRel.z));
    stage_angles_from_dir(wDir, out7[3], out7[4]);
    out7[5] = std::clamp(std::remainder(sc.roll, 360.f), -180.f, 180.f);
    out7[6] = std::clamp(sc.hfov, 16.f, 120.f);
}

inline StageCameraPose resolve_camera_key(const CameraKey& k, const StageCameraPose& base) noexcept {
    StageCameraPose out{};
    if (k.mode == CameraMode::Absolute) {
        const float dist = std::clamp(k.distance, kMinCameraAbsDistance, 8000.f);
        out.pitch = std::clamp(k.pitch, -89.f, 89.f);
        out.yaw = std::remainder(k.yaw, 360.f);
        out.dir = stage_dir_from_angles(out.pitch, out.yaw);
        out.eye = k.pos - out.dir * dist;
        out.roll = std::clamp(std::remainder(k.roll, 360.f), -180.f, 180.f);
        out.hfov = std::clamp(k.fov, 16.f, 120.f);
        out.focusDist = dist;
        return out;
    }
    const V3 fwd = length(base.dir) > 1e-5f ? unit(base.dir) : V3{-1.f, 0.f, 0.f};
    V3 right = wuwa_live_pose::cross(V3{0.f, 0.f, 1.f}, fwd);
    if (length(right) < 1e-4f) {
        const float yr = base.yaw * kCamDeg2Rad;
        right = unit(V3{-std::sin(yr), std::cos(yr), 0.f});
    } else {
        right = unit(right);
    }
    const V3 up{0.f, 0.f, 1.f};
    // Offset convention: pos.x = screen right, pos.y = look forward, pos.z = world up, distance > 0 pulls back (-fwd).
    out.eye = base.eye + right * k.pos.x + fwd * k.pos.y + up * k.pos.z - fwd * k.distance;
    out.pitch = std::clamp(base.pitch + k.pitch, -89.f, 89.f);
    out.yaw = std::remainder(base.yaw + k.yaw, 360.f);
    out.dir = stage_dir_from_angles(out.pitch, out.yaw);
    out.roll = std::clamp(std::remainder(base.roll + k.roll, 360.f), -180.f, 180.f);
    out.hfov = std::clamp(base.hfov + k.fov, 16.f, 120.f);
    out.focusDist = std::clamp(base.focusDist + k.distance, kMinCameraAbsDistance, 8000.f);
    return out;
}

inline StageCameraPose blend_stage_camera_poses(const StageCameraPose& a, const StageCameraPose& b, float f) noexcept {
    f = std::clamp(f, 0.f, 1.f);
    if (f <= 1e-6f) return a;
    if (f >= 1.f - 1e-6f) return b;
    StageCameraPose out{};
    out.eye = a.eye + (b.eye - a.eye) * f;
    out.pitch = std::clamp(a.pitch + (b.pitch - a.pitch) * f, -89.f, 89.f);
    out.yaw = std::remainder(a.yaw + std::remainder(b.yaw - a.yaw, 360.f) * f, 360.f);
    out.dir = stage_dir_from_angles(out.pitch, out.yaw);
    out.roll = std::clamp(std::remainder(a.roll + std::remainder(b.roll - a.roll, 360.f) * f, 360.f), -180.f, 180.f);
    out.hfov = std::clamp(a.hfov + (b.hfov - a.hfov) * f, 16.f, 120.f);
    out.focusDist = std::clamp(a.focusDist + (b.focusDist - a.focusDist) * f, kMinCameraAbsDistance, 8000.f);
    return out;
}

inline void clamp_stage_camera_floor(StageCameraPose& pose, bool retargetOnClamp) noexcept {
    if (pose.eye.z >= kCameraFloorClearanceCm) return;
    const V3 oldTarget = pose.eye + pose.dir * (std::max)(pose.focusDist, kMinCameraAbsDistance);
    pose.eye.z = kCameraFloorClearanceCm;
    if (retargetOnClamp) {
        const V3 redir = oldTarget - pose.eye;
        const float d = length(redir);
        if (d > kMinCameraAbsDistance) {
            pose.dir = unit(redir);
            stage_angles_from_dir(pose.dir, pose.pitch, pose.yaw);
            pose.focusDist = std::clamp(d, kMinCameraAbsDistance, 8000.f);
        }
    }
}

inline CameraKey make_absolute_camera_key(float time, const StageCameraPose& sc,
                                          float blendWeight = 1.f, Interp interp = Interp::Smooth) noexcept {
    CameraKey ck{};
    ck.time = (std::max)(0.f, time);
    ck.interp = interp;
    ck.mode = CameraMode::Absolute;
    const float dist = std::clamp(sc.focusDist, kMinCameraAbsDistance, 8000.f);
    const V3 d = length(sc.dir) > 1e-6f ? unit(sc.dir) : stage_dir_from_angles(sc.pitch, sc.yaw);
    ck.pos = sc.eye + d * dist;
    ck.distance = dist;
    stage_angles_from_dir(d, ck.pitch, ck.yaw);
    ck.roll = std::clamp(std::remainder(sc.roll, 360.f), -180.f, 180.f);
    ck.fov = std::clamp(sc.hfov, 16.f, 120.f);
    ck.blendWeight = std::clamp(blendWeight, 0.f, 1.f);
    sanitize_camera_key(ck);
    return ck;
}

// Invert resolve_camera_key(Offset, base) == desired so users dragging 3D view in "Follow song camera (Offset)"
// mode get exact live offset tracking without freezing the original song's dynamic camera motion!
inline CameraKey make_offset_camera_key(float time, const StageCameraPose& base,
                                        const StageCameraPose& desired,
                                        float blendWeight = 1.f, Interp interp = Interp::Smooth) noexcept {
    CameraKey ck{};
    ck.time = (std::max)(0.f, time);
    ck.interp = interp;
    ck.mode = CameraMode::Offset;
    const V3 fwd = length(base.dir) > 1e-5f ? unit(base.dir) : V3{-1.f, 0.f, 0.f};
    V3 right = wuwa_live_pose::cross(V3{0.f, 0.f, 1.f}, fwd);
    if (length(right) < 1e-4f) {
        const float yr = base.yaw * kCamDeg2Rad;
        right = unit(V3{-std::sin(yr), std::cos(yr), 0.f});
    } else {
        right = unit(right);
    }
    const V3 delta = desired.eye - base.eye;
    const float projRight = wuwa_live_pose::dot(delta, right);
    const V3 rem = delta - right * projRight;
    const float horizSq = fwd.x * fwd.x + fwd.y * fwd.y;
    float fOff = 0.f;
    float zOff = rem.z;
    if (horizSq > 1e-6f) {
        fOff = (rem.x * fwd.x + rem.y * fwd.y) / horizSq;
        zOff = rem.z - fwd.z * fOff;
    }
    ck.pos = {projRight, 0.f, zOff};
    ck.distance = -fOff;
    ck.pitch = std::clamp(desired.pitch - base.pitch, -89.f, 89.f);
    ck.yaw = std::remainder(desired.yaw - base.yaw, 360.f);
    ck.roll = std::clamp(std::remainder(desired.roll - base.roll, 360.f), -180.f, 180.f);
    ck.fov = std::clamp(desired.hfov - base.hfov, -60.f, 80.f);
    ck.blendWeight = std::clamp(blendWeight, 0.f, 1.f);
    sanitize_camera_key(ck);
    return ck;
}

inline CameraKey camera_key_from_span(const CameraSpan& sp) noexcept {
    CameraKey k{};
    k.time = sp.tStart;
    k.interp = Interp::Smooth;
    k.mode = sp.mode;
    k.pos = sp.pos;
    k.distance = sp.distance;
    k.pitch = sp.pitch;
    k.yaw = sp.yaw;
    k.roll = sp.roll;
    k.fov = sp.fov;
    k.blendWeight = sp.blendWeight;
    return k;
}

inline CameraSpan camera_span_from_key(const CameraKey& k, bool hardCut = false) noexcept {
    CameraSpan sp{};
    sp.mode = k.mode;
    sp.pos = k.pos;
    sp.distance = k.distance;
    sp.pitch = k.pitch;
    sp.yaw = k.yaw;
    sp.roll = k.roll;
    sp.fov = k.fov;
    sp.blendWeight = k.blendWeight;
    sp.hardCut = hardCut;
    return sp;
}

inline float eval_camera_span_envelope(const CameraSpan& sp, float time) noexcept {
    if (sp.hardCut) return (time >= sp.tStart && time <= sp.tEnd) ? 1.f : 0.f;
    if (time < sp.tIn || time > sp.tOut) return 0.f;
    if (time >= sp.tStart && time <= sp.tEnd) return 1.f;
    if (time < sp.tStart) {
        const float denom = sp.tStart - sp.tIn;
        if (denom <= 1e-6f) return 1.f;
        return smooth_weight((time - sp.tIn) / denom);
    }
    const float denom = sp.tOut - sp.tEnd;
    if (denom <= 1e-6f) return 1.f;
    return 1.f - smooth_weight((time - sp.tEnd) / denom);
}

struct CameraPair {const CameraKey* left{};const CameraKey* right{};};
inline CameraPair camera_pair(const std::vector<CameraKey>& keys,float time){
    const auto p = eval_key_pair(keys, time);
    return {p.left, p.right};
}
inline float camera_factor(const CameraKey& k,size_t ch,float u){
    if(k.interp==Interp::Smooth&&k.ease[ch].enabled)return k.ease[ch].sample(u);
    return eval_interp_factor(k.interp,u,u>=1);
}

inline bool is_camera_step_crossing(const TimelineEdit* edit, float prevTime, float currTime) noexcept {
    if (!edit || !edit->has_camera_edits()) return false;
    const float lo = (std::min)(prevTime, currTime);
    const float hi = (std::max)(prevTime, currTime);
    if (hi - lo <= 1e-6f) return false;
    const auto& keys = edit->cameraKeys;
    for(const auto& k:keys)if(k.scope&&((lo<k.lo&&hi>=k.lo)||(lo<=k.hi&&hi>k.hi)))return true;
    for (size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].interp != Interp::Step) continue;
        for (size_t j = i + 1; j < keys.size(); ++j) {
            if (!keys[i].same_range(keys[j])) continue;
            const float boundary = keys[j].time;
            if (lo < boundary && hi >= boundary) return true;
            break;
        }
    }
    for (const auto& sp : edit->cameraSpans) {
        if (!sp.hardCut) continue;
        if ((lo < sp.tStart && hi >= sp.tStart) || (lo <= sp.tEnd && hi > sp.tEnd)) return true;
    }
    return false;
}

inline bool eval_timeline_camera(const TimelineEdit* edit, float time,
                                 const StageCameraPose& base, CameraEvalResult& out) noexcept {
    out = {};
    out.pose = base;
    if (!edit || !edit->has_camera_edits()) return false;

    // 1) Evaluate continuous CameraKeys track (if any).
    StageCameraPose underPose = base;
    bool underActive = false;
    bool underFullAbs = false;
    float underWeight = 0.f;

    const auto& keys = edit->cameraKeys;
    const auto pair=camera_pair(keys,time);
    if(pair.left){
        StageCameraPose keyPose{};
        float effWeight{};
        bool allAbs{};
        if(pair.left==pair.right){
            const auto& k=*pair.left;
            keyPose=resolve_camera_key(k,base);
            effWeight=k.blendWeight;
            allAbs=k.mode==CameraMode::Absolute;
        }else{
            const auto& k0=*pair.left;
            const auto& k1=*pair.right;
            const float dt = k1.time - k0.time;
            const float u = dt > 1e-6f ? std::clamp((time - k0.time) / dt, 0.f, 1.f) : 1.f;
            const float f = eval_interp_factor(k0.interp, u, time >= k1.time);
            effWeight = std::clamp(k0.blendWeight + (k1.blendWeight - k0.blendWeight) * f, 0.f, 1.f);

            if (k0.mode == CameraMode::Absolute && k1.mode == CameraMode::Absolute) {
                CameraKey mid{};
                mid.mode = CameraMode::Absolute;
                mid.pos = {std::lerp(k0.pos.x,k1.pos.x,camera_factor(k0,0,u)), std::lerp(k0.pos.y,k1.pos.y,camera_factor(k0,1,u)), std::lerp(k0.pos.z,k1.pos.z,camera_factor(k0,2,u))};
                mid.distance = k0.distance + (k1.distance - k0.distance) * camera_factor(k0,3,u);
                mid.pitch = k0.pitch + (k1.pitch - k0.pitch) * camera_factor(k0,4,u);
                mid.yaw = std::remainder(k0.yaw + std::remainder(k1.yaw - k0.yaw, 360.f) * camera_factor(k0,5,u), 360.f);
                mid.roll = std::remainder(k0.roll + std::remainder(k1.roll - k0.roll, 360.f) * camera_factor(k0,6,u), 360.f);
                mid.fov = k0.fov + (k1.fov - k0.fov) * camera_factor(k0,7,u);
                mid.blendWeight = effWeight;
                keyPose = resolve_camera_key(mid, base);
                allAbs = true;
            } else if (k0.mode == CameraMode::Offset && k1.mode == CameraMode::Offset) {
                CameraKey mid{};
                mid.mode = CameraMode::Offset;
                mid.pos = {std::lerp(k0.pos.x,k1.pos.x,camera_factor(k0,0,u)), std::lerp(k0.pos.y,k1.pos.y,camera_factor(k0,1,u)), std::lerp(k0.pos.z,k1.pos.z,camera_factor(k0,2,u))};
                mid.distance = k0.distance + (k1.distance - k0.distance) * camera_factor(k0,3,u);
                mid.pitch = k0.pitch + (k1.pitch - k0.pitch) * camera_factor(k0,4,u);
                mid.yaw = std::remainder(k0.yaw + std::remainder(k1.yaw - k0.yaw, 360.f) * camera_factor(k0,5,u), 360.f);
                mid.roll = std::remainder(k0.roll + std::remainder(k1.roll - k0.roll, 360.f) * camera_factor(k0,6,u), 360.f);
                mid.fov = k0.fov + (k1.fov - k0.fov) * camera_factor(k0,7,u);
                mid.blendWeight = effWeight;
                keyPose = resolve_camera_key(mid, base);
                allAbs = false;
            } else {
                // Cross-mode (Offset <-> Absolute): resolve both endpoints in stage camera space first, then blend!
                const StageCameraPose p0 = resolve_camera_key(k0, base);
                const StageCameraPose p1 = resolve_camera_key(k1, base);
                keyPose = blend_stage_camera_poses(p0, p1, f);
                allAbs = (f <= 1e-5f && k0.mode == CameraMode::Absolute) ||
                         (f >= 1.f - 1e-5f && k1.mode == CameraMode::Absolute);
            }
        }
        underWeight = effWeight;
        if (effWeight > 1e-4f) {
            underActive = true;
            underFullAbs = allAbs && effWeight >= 0.999f;
            underPose = effWeight >= 0.9999f ? keyPose : blend_stage_camera_poses(base, keyPose, effWeight);
        }
    }

    // Join only touching soft clips. Both targets use the same underlying camera.
    if(pair.left&&pair.left->scope&&underActive){
        out.active=true;out.pose=underPose;out.fullAbsolute=underFullAbs;out.blendWeight=underWeight;
        clamp_stage_camera_floor(out.pose,out.fullAbsolute);
        return true;
    }
    for(size_t i=1;i<edit->cameraSpans.size();++i){
        const auto& a=edit->cameraSpans[i-1];const auto& b=edit->cameraSpans[i];
        if(a.hardCut||b.hardCut||std::abs(b.tIn-a.tOut)>.00001f||time<a.tEnd||time>b.tStart||b.tStart<=a.tEnd)continue;
        auto target=[&](const CameraSpan& sp){
            return blend_stage_camera_poses(underPose,resolve_camera_key(camera_key_from_span(sp),underPose),sp.blendWeight);
        };
        const float f=smooth_weight((time-a.tEnd)/(b.tStart-a.tEnd));
        out.active=true;out.pose=blend_stage_camera_poses(target(a),target(b),f);
        out.blendWeight=std::lerp(a.blendWeight,b.blendWeight,f);
        out.fullAbsolute=a.mode==CameraMode::Absolute&&b.mode==CameraMode::Absolute&&out.blendWeight>=.999f;
        clamp_stage_camera_floor(out.pose,out.fullAbsolute);return true;
    }
    // 2) Layer local CameraSpan (outside [tIn, tOut] returns 0 so original song camera keeps moving!).
    for (const auto& sp : edit->cameraSpans) {
        if (time < sp.tIn || time > sp.tOut) continue;
        const float env = eval_camera_span_envelope(sp, time);
        const float spanW = std::clamp(env * sp.blendWeight, 0.f, 1.f);
        if (spanW <= 1e-4f) continue;
        const StageCameraPose targetPose = resolve_camera_key(camera_key_from_span(sp), underPose);
        out.active = true;
        out.blendWeight = spanW;
        out.fullAbsolute = (sp.mode == CameraMode::Absolute && spanW >= 0.999f) ||
                           (underFullAbs && spanW < 0.999f && sp.mode == CameraMode::Absolute);
        out.pose = spanW >= 0.9999f ? targetPose : blend_stage_camera_poses(underPose, targetPose, spanW);
        clamp_stage_camera_floor(out.pose, out.fullAbsolute);
        return true;
    }

    if (!underActive) {
        out.active = false;
        out.blendWeight = 0.f;
        out.fullAbsolute = false;
        out.pose = base;
        return false;
    }

    out.active = true;
    out.blendWeight = underWeight;
    out.fullAbsolute = underFullAbs;
    out.pose = underPose;
    clamp_stage_camera_floor(out.pose, out.fullAbsolute);
    return true;
}

// Single Source of Truth runtime state machine for Stage 2B camera track takeover.
// Shared identically by WuWaLiveAddon.cpp (live game) and Test-TimelineFaceCamera.cpp (offline tests).
struct TimelineCameraController {
    bool freeBaseValid{};
    uint64_t freeBaseGen{};
    float freeBasePose7[7]{};
    bool hasPrevTime{};
    uint64_t prevGen{};
    float prevTime{-1.f};
    bool activeLastFrame{};

    void reset() noexcept {
        freeBaseValid = false;
        freeBaseGen = 0;
        hasPrevTime = false;
        prevGen = 0;
        prevTime = -1.f;
        activeLastFrame = false;
    }

    void clear_free_base() noexcept {
        freeBaseValid = false;
        freeBaseGen = 0;
    }

    // Freeze Free Camera pose BEFORE takeover so Offset mode NEVER accumulates frame-to-frame!
    void ensure_free_base(uint64_t gen, const float snapshotPose7[7]) noexcept {
        if (!freeBaseValid || freeBaseGen != gen) {
            for (int i = 0; i < 7; ++i) freeBasePose7[i] = snapshotPose7[i];
            freeBaseGen = gen;
            freeBaseValid = true;
        }
    }

    bool evaluate(const TimelineEdit* edit, uint64_t gen, float evalTime,
                  const StageCameraPose& baseStage, bool baseCut, bool isFreeBase,
                  CameraEvalResult& outRes, bool& outForceCut) noexcept {
        const bool genChanged = !hasPrevTime || prevGen != gen;
        const bool seekOrWrap = !genChanged && (evalTime < prevTime - 0.05f || std::abs(evalTime - prevTime) > 0.18f);
        const bool stepCrossed = (!genChanged && !seekOrWrap) && is_camera_step_crossing(edit, prevTime, evalTime);
        const bool entered = !activeLastFrame;
        const bool active = eval_timeline_camera(edit, evalTime, baseStage, outRes);
        outForceCut = genChanged || seekOrWrap || stepCrossed || entered || (!outRes.fullAbsolute && baseCut);
        prevGen = gen;
        prevTime = evalTime;
        hasPrevTime = true;
        activeLastFrame = active;
        if (!active || !isFreeBase) clear_free_base();
        return active;
    }
};

} // namespace wuwa_live_timeline
