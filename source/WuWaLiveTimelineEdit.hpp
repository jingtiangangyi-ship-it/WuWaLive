#pragma once
// Non-destructive multi-actor MMD timeline edit data model, WLE1 serializer,
// 64-step Undo/Redo history, and crash-safe paired WLP3/WLE1 persistence helpers.
#include "WuWaLivePoseMath.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace wuwa_live_timeline {
using wuwa_live_pose::Q;
using wuwa_live_pose::V3;

inline constexpr int kMaxActors = 6;
inline constexpr int kBodyJoints = 22;
inline constexpr int kFingerJoints = 30;
inline constexpr int kPoseJoints = 52;
inline constexpr int kChRootX = 52;
inline constexpr int kChRootY = 53;
inline constexpr int kChRootZ = 54;
inline constexpr int kChRootYaw = 55;
inline constexpr int kNumPoseChannels = 56;
inline constexpr int kFaceChannels = 180; // 180 WW morph expression channels per actor

inline constexpr float kMaxRootPosCm = 500.f;
inline constexpr float kMaxContactLocalOffsetCm = 100.f;
inline constexpr float kMaxContactStageCoordCm = 5000.f;
inline constexpr size_t kMaxContacts = 256;
inline constexpr float kKeyMergeEps = 0.001f; // 1 ms merge window on same (slot, channel)
inline constexpr size_t kMaxWleBytes = 8u * 1024u * 1024u; // 8 MB hard read/write limit
inline constexpr size_t kMaxUndoSteps = 64;

enum class ContactLimb : uint8_t { LeftHand = 0, RightHand = 1, LeftFoot = 2, RightFoot = 3 };
enum class ContactTargetType : uint8_t { ActorAnchor = 0, StagePoint = 1 };
enum class ContactAnchor : uint8_t {
    LeftPalm = 0,
    RightPalm = 1,
    LeftShoulder = 2,
    RightShoulder = 3,
    Waist = 4,
    Head = 5
};

enum class ContactReject : uint8_t {
    Ok = 0,
    ReadOnly,
    InvalidArgs,
    LimitReached,
    SelfContact,
    SameSourceOverlap,
    CycleDependency,
    NotSwappable
};

inline constexpr bool is_hand_limb(ContactLimb limb) noexcept {
    return limb == ContactLimb::LeftHand || limb == ContactLimb::RightHand;
}
inline constexpr bool is_palm_anchor(ContactAnchor anchor) noexcept {
    return anchor == ContactAnchor::LeftPalm || anchor == ContactAnchor::RightPalm;
}
inline constexpr ContactLimb mirror_contact_limb(ContactLimb limb) noexcept {
    switch (limb) {
    case ContactLimb::LeftHand:  return ContactLimb::RightHand;
    case ContactLimb::RightHand: return ContactLimb::LeftHand;
    case ContactLimb::LeftFoot:  return ContactLimb::RightFoot;
    case ContactLimb::RightFoot: return ContactLimb::LeftFoot;
    default:                     return limb;
    }
}
inline constexpr ContactAnchor mirror_contact_anchor(ContactAnchor anchor) noexcept {
    switch (anchor) {
    case ContactAnchor::LeftPalm:      return ContactAnchor::RightPalm;
    case ContactAnchor::RightPalm:     return ContactAnchor::LeftPalm;
    case ContactAnchor::LeftShoulder:  return ContactAnchor::RightShoulder;
    case ContactAnchor::RightShoulder: return ContactAnchor::LeftShoulder;
    case ContactAnchor::Waist:         return ContactAnchor::Waist;
    case ContactAnchor::Head:          return ContactAnchor::Head;
    default:                           return anchor;
    }
}
inline constexpr int contact_limb_joint(ContactLimb limb) noexcept {
    switch (limb) {
    case ContactLimb::LeftHand:  return 9;
    case ContactLimb::RightHand: return 13;
    case ContactLimb::LeftFoot:  return 16;
    case ContactLimb::RightFoot: return 20;
    default:                     return 9;
    }
}
inline constexpr int contact_anchor_joint(ContactAnchor anchor) noexcept {
    switch (anchor) {
    case ContactAnchor::LeftPalm:      return 9;
    case ContactAnchor::RightPalm:     return 13;
    case ContactAnchor::LeftShoulder:  return 7;
    case ContactAnchor::RightShoulder: return 11;
    case ContactAnchor::Waist:         return 1;
    case ContactAnchor::Head:          return 5;
    default:                           return 9;
    }
}

enum class Interp : uint8_t { Smooth = 0, Linear = 1, Step = 2 };

struct KeyEase {
    float x1 = .333333f, y1 = 0.f, x2 = .666667f, y2 = 1.f;
    bool enabled = false;
    bool operator==(const KeyEase&) const = default;
    bool valid() const noexcept {
        return std::isfinite(x1) && std::isfinite(y1) && std::isfinite(x2) && std::isfinite(y2) &&
               0.f <= x1 && x1 <= x2 && x2 <= 1.f && 0.f <= y1 && y1 <= 1.f && 0.f <= y2 && y2 <= 1.f;
    }
    float sample(float u) const noexcept {
        if (u <= 0.f || u >= 1.f) return std::clamp(u, 0.f, 1.f);
        auto cubic = [](float t, float a, float b) {
            const float v = 1.f - t;
            return 3.f * v * v * t * a + 3.f * v * t * t * b + t * t * t;
        };
        float l = 0.f, r = 1.f;
        for (int i = 0; i < 16; ++i) {
            const float m = (l + r) * .5f;
            if (cubic(m, x1, x2) < u) l = m; else r = m;
        }
        return cubic((l + r) * .5f, y1, y2);
    }
};
using CameraEase = KeyEase;

inline bool valid_key_scope_and_ease(int scope, float time, float lo, float hi, const KeyEase& ease) noexcept {
    if (!std::isfinite(time) || time < 0.f || !ease.valid()) return false;
    if (scope < 0 || scope > 2) return false;
    if (!std::isfinite(lo) || !std::isfinite(hi) || lo < 0.f) return false;
    if (scope != 0 && (hi < lo || time < lo || time > hi)) return false;
    return true;
}

template<class KeyT>
inline bool key_sort_less(const KeyT& a, const KeyT& b) noexcept {
    if (a.time != b.time) return a.time < b.time;
    if (a.scope != b.scope) return a.scope < b.scope;
    if (a.lo != b.lo) return a.lo < b.lo;
    return a.hi < b.hi;
}

struct ContactKey {
    float time{};
    Interp interp{Interp::Smooth};
    float strength{1.f};
    V3 sourceLocalOffset{};
    V3 targetOffset{};
    KeyEase ease{};

    bool operator==(const ContactKey& o) const noexcept {
        return time == o.time && interp == o.interp && strength == o.strength &&
               sourceLocalOffset.x == o.sourceLocalOffset.x &&
               sourceLocalOffset.y == o.sourceLocalOffset.y &&
               sourceLocalOffset.z == o.sourceLocalOffset.z &&
               targetOffset.x == o.targetOffset.x &&
               targetOffset.y == o.targetOffset.y &&
               targetOffset.z == o.targetOffset.z &&
               ease == o.ease;
    }
    bool operator!=(const ContactKey& o) const noexcept { return !(*this == o); }
};

struct ContactLock {
    uint32_t id{};
    bool enabled{true};
    int sourceActor{-1};
    ContactLimb sourceLimb{ContactLimb::RightHand};
    V3 sourceLocalOffset{};
    ContactTargetType targetType{ContactTargetType::ActorAnchor};
    int targetActor{-1};
    ContactAnchor targetAnchor{ContactAnchor::LeftPalm};
    V3 targetOffset{};
    float start{};
    float end{};
    float fadeIn{0.30f};
    float fadeOut{0.30f};
    float strength{1.f};
    std::vector<ContactKey> keys;

    bool operator==(const ContactLock& o) const noexcept {
        return id == o.id && enabled == o.enabled &&
               sourceActor == o.sourceActor && sourceLimb == o.sourceLimb &&
               sourceLocalOffset.x == o.sourceLocalOffset.x &&
               sourceLocalOffset.y == o.sourceLocalOffset.y &&
               sourceLocalOffset.z == o.sourceLocalOffset.z &&
               targetType == o.targetType && targetActor == o.targetActor &&
               targetAnchor == o.targetAnchor &&
               targetOffset.x == o.targetOffset.x &&
               targetOffset.y == o.targetOffset.y &&
               targetOffset.z == o.targetOffset.z &&
               start == o.start && end == o.end &&
               fadeIn == o.fadeIn && fadeOut == o.fadeOut &&
               strength == o.strength && keys == o.keys;
    }
    bool operator!=(const ContactLock& o) const noexcept { return !(*this == o); }
};

inline const char* contact_limb_token(ContactLimb limb) noexcept {
    switch (limb) {
    case ContactLimb::LeftHand:  return "LH";
    case ContactLimb::RightHand: return "RH";
    case ContactLimb::LeftFoot:  return "LF";
    case ContactLimb::RightFoot: return "RF";
    default:                     return "RH";
    }
}
inline bool parse_contact_limb_token(std::string_view tok, ContactLimb& out) noexcept {
    if (tok == "LH") { out = ContactLimb::LeftHand;  return true; }
    if (tok == "RH") { out = ContactLimb::RightHand; return true; }
    if (tok == "LF") { out = ContactLimb::LeftFoot;  return true; }
    if (tok == "RF") { out = ContactLimb::RightFoot; return true; }
    return false;
}
inline const char* contact_target_type_token(ContactTargetType t) noexcept {
    return t == ContactTargetType::StagePoint ? "STAGE" : "ACTOR";
}
inline bool parse_contact_target_type_token(std::string_view tok, ContactTargetType& out) noexcept {
    if (tok == "ACTOR") { out = ContactTargetType::ActorAnchor; return true; }
    if (tok == "STAGE") { out = ContactTargetType::StagePoint;  return true; }
    return false;
}
inline const char* contact_anchor_token(ContactAnchor a) noexcept {
    switch (a) {
    case ContactAnchor::LeftPalm:      return "LPALM";
    case ContactAnchor::RightPalm:     return "RPALM";
    case ContactAnchor::LeftShoulder:  return "LSHOULDER";
    case ContactAnchor::RightShoulder: return "RSHOULDER";
    case ContactAnchor::Waist:         return "WAIST";
    case ContactAnchor::Head:          return "HEAD";
    default:                           return "LPALM";
    }
}
inline bool parse_contact_anchor_token(std::string_view tok, ContactAnchor& out) noexcept {
    if (tok == "LPALM")     { out = ContactAnchor::LeftPalm;      return true; }
    if (tok == "RPALM")     { out = ContactAnchor::RightPalm;     return true; }
    if (tok == "LSHOULDER") { out = ContactAnchor::LeftShoulder;  return true; }
    if (tok == "RSHOULDER") { out = ContactAnchor::RightShoulder; return true; }
    if (tok == "WAIST")     { out = ContactAnchor::Waist;         return true; }
    if (tok == "HEAD")      { out = ContactAnchor::Head;          return true; }
    if (tok == "NONE")      { out = ContactAnchor::LeftPalm;      return true; }
    return false;
}
inline bool sanitize_contact(ContactLock& c) noexcept {
    if (c.sourceActor < 0 || c.sourceActor >= kMaxActors) return false;
    if (!wuwa_live_pose::finite(c.sourceLocalOffset) || !wuwa_live_pose::finite(c.targetOffset)) return false;
    if (!std::isfinite(c.start) || !std::isfinite(c.end) || !std::isfinite(c.fadeIn) ||
        !std::isfinite(c.fadeOut) || !std::isfinite(c.strength)) return false;
    if (c.start < 0.f || c.end <= c.start + 1e-5f || c.fadeIn < 0.f || c.fadeOut < 0.f) return false;
    c.strength = std::clamp(c.strength, 0.f, 1.f);
    c.sourceLocalOffset.x = std::clamp(c.sourceLocalOffset.x, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
    c.sourceLocalOffset.y = std::clamp(c.sourceLocalOffset.y, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
    c.sourceLocalOffset.z = std::clamp(c.sourceLocalOffset.z, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
    if (c.targetType == ContactTargetType::ActorAnchor) {
        if (c.targetActor < 0 || c.targetActor >= kMaxActors) return false;
        c.targetOffset.x = std::clamp(c.targetOffset.x, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
        c.targetOffset.y = std::clamp(c.targetOffset.y, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
        c.targetOffset.z = std::clamp(c.targetOffset.z, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
    } else {
        c.targetActor = -1;
        c.targetOffset.x = std::clamp(c.targetOffset.x, -kMaxContactStageCoordCm, kMaxContactStageCoordCm);
        c.targetOffset.y = std::clamp(c.targetOffset.y, -kMaxContactStageCoordCm, kMaxContactStageCoordCm);
        c.targetOffset.z = std::clamp(c.targetOffset.z, -kMaxContactStageCoordCm, kMaxContactStageCoordCm);
    }
    const float tgtLim = c.targetType == ContactTargetType::ActorAnchor ? kMaxContactLocalOffsetCm : kMaxContactStageCoordCm;
    for (auto& k : c.keys) {
        if (!std::isfinite(k.time) || !std::isfinite(k.strength) ||
            !wuwa_live_pose::finite(k.sourceLocalOffset) || !wuwa_live_pose::finite(k.targetOffset) ||
            !k.ease.valid()) return false;
        k.time = std::clamp(k.time, c.start, c.end);
        k.strength = std::clamp(k.strength, 0.f, 1.f);
        k.sourceLocalOffset.x = std::clamp(k.sourceLocalOffset.x, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
        k.sourceLocalOffset.y = std::clamp(k.sourceLocalOffset.y, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
        k.sourceLocalOffset.z = std::clamp(k.sourceLocalOffset.z, -kMaxContactLocalOffsetCm, kMaxContactLocalOffsetCm);
        k.targetOffset.x = std::clamp(k.targetOffset.x, -tgtLim, tgtLim);
        k.targetOffset.y = std::clamp(k.targetOffset.y, -tgtLim, tgtLim);
        k.targetOffset.z = std::clamp(k.targetOffset.z, -tgtLim, tgtLim);
    }
    if (c.keys.size() > 1) {
        std::sort(c.keys.begin(), c.keys.end(), [](const ContactKey& a, const ContactKey& b) { return a.time < b.time; });
        size_t w = 0;
        for (size_t i = 0; i < c.keys.size(); ++i) {
            if (w > 0 && std::abs(c.keys[w - 1].time - c.keys[i].time) <= kKeyMergeEps)
                c.keys[w - 1] = c.keys[i];
            else
                c.keys[w++] = c.keys[i];
        }
        c.keys.resize(w);
    }
    return true;
}

inline constexpr bool is_joint_channel(int ch) noexcept { return ch >= 0 && ch < kPoseJoints; }
inline constexpr bool is_root_pos_channel(int ch) noexcept { return ch >= kChRootX && ch <= kChRootZ; }
inline constexpr bool is_root_yaw_channel(int ch) noexcept { return ch == kChRootYaw; }
inline constexpr bool is_valid_channel(int ch) noexcept { return ch >= 0 && ch < kNumPoseChannels; }
inline constexpr bool is_valid_face_channel(int ch) noexcept { return ch >= 0 && ch < kFaceChannels; }
inline constexpr bool is_common_gaze_channel(int ch) noexcept { return ch >= 18 && ch <= 21; }
inline constexpr bool is_separate_gaze_channel(int ch) noexcept { return ch >= 116 && ch <= 123; }
inline constexpr bool is_any_gaze_channel(int ch) noexcept { return is_common_gaze_channel(ch) || is_separate_gaze_channel(ch); }

// Classify each of the 180 expression channels into 4 intuitive timeline sub-track groups:
// 0 = Brows & Eyes, 1 = Mouth & Vowels, 2 = Gaze, 3 = Other / Face shape.
inline int face_channel_group(int ch) noexcept {
    if (!is_valid_face_channel(ch)) return 3;
    if (is_any_gaze_channel(ch)) return 2;
    const char* name = wuwa_live_pose::expressions[size_t(ch)];
    if (!name || !name[0]) return 3;
    if (name[0] == 'E' && (name[1] == '_' || name[1] == '\0')) return name[1] == '\0' ? 1 : 0; // "E" vowel vs "E_*" eyes
    if (name[0] == 'B' && name[1] == '_') return 0; // brows
    if (name[0] == 'P' && name[1] == 'u') return 0; // Pupil_Scale
    if ((name[0] == 'M' && name[1] == '_') ||
        (name[0] == 'A' && (name[1] == '\0' || (name[1] == 'a' && name[2] == '\0'))) ||
        (name[0] == 'I' && name[1] == '\0') ||
        (name[0] == 'O' && name[1] == '\0') ||
        (name[0] == 'U' && (name[1] == '\0' || name[1] == 'T')) ||
        (name[0] == 'P' && name[1] == '_' && name[2] == 'M')) return 1;
    return 3;
}

enum class FaceMode : uint8_t { Additive = 0, Override = 1 };

inline const char* face_mode_token(FaceMode m) noexcept {
    return m == FaceMode::Override ? "OVR" : "ADD";
}
inline bool parse_face_mode_token(std::string_view tok, FaceMode& out) noexcept {
    if (tok == "ADD") { out = FaceMode::Additive; return true; }
    if (tok == "OVR") { out = FaceMode::Override; return true; }
    return false;
}

struct FaceKey {
    float time{};
    Interp interp{Interp::Smooth};
    FaceMode mode{FaceMode::Additive};
    float value{};
    float overrideAlpha{1.f};
    int scope{}; // 0 whole song (legacy), 1 shot, 2 explicit A-B
    float lo{}, hi{};
    KeyEase ease{};

    bool covers(float t) const noexcept { return !scope || (t >= lo && t <= hi); }
    bool same_range(const FaceKey& k) const noexcept { return scope == k.scope && lo == k.lo && hi == k.hi; }
    bool operator==(const FaceKey& o) const noexcept {
        return same_range(o) && ease == o.ease &&
               time == o.time && interp == o.interp && mode == o.mode &&
               value == o.value && overrideAlpha == o.overrideAlpha;
    }
    bool operator!=(const FaceKey& o) const noexcept { return !(*this == o); }
};

struct FaceSpan {
    uint32_t id{};
    int channel{};
    FaceMode mode{FaceMode::Additive};
    float tIn{};
    float tStart{};
    float tEnd{};
    float tOut{};
    float target{};
    float overrideAlpha{1.f};

    bool operator==(const FaceSpan& o) const noexcept {
        return id == o.id && channel == o.channel && mode == o.mode &&
               tIn == o.tIn && tStart == o.tStart && tEnd == o.tEnd && tOut == o.tOut &&
               target == o.target && overrideAlpha == o.overrideAlpha;
    }
    bool operator!=(const FaceSpan& o) const noexcept { return !(*this == o); }
};

struct FaceChannelTrack {
    std::vector<FaceKey> keys;
    std::vector<FaceSpan> spans;

    bool empty() const noexcept { return keys.empty() && spans.empty(); }
    bool operator==(const FaceChannelTrack& o) const noexcept { return keys == o.keys && spans == o.spans; }
    bool operator!=(const FaceChannelTrack& o) const noexcept { return !(*this == o); }
};

// Stage 2A-r2: 5-axis tongue timeline channels matching WuWaLiveOral.cs / ActorStage::offsets.tongue:
// 0=Reach [0,100], 1=Curl [-100,100], 2=Side [-100,100], 3=Arch [-100,100], 4=Roll [-100,100].
inline constexpr int kTongueChannels = 5;
inline bool is_valid_tongue_channel(int ch) noexcept { return ch >= 0 && ch < kTongueChannels; }
inline float clamp_tongue_value(int ch, float v) noexcept {
    if (!std::isfinite(v)) return 0.f;
    return ch == 0 ? std::clamp(v, 0.f, 100.f) : std::clamp(v, -100.f, 100.f);
}

struct TongueKey {
    float time{};
    Interp interp{Interp::Smooth};
    float value{};
    int scope{}; // 0 whole song (legacy), 1 shot, 2 explicit A-B
    float lo{}, hi{};
    KeyEase ease{};

    bool covers(float t) const noexcept { return !scope || (t >= lo && t <= hi); }
    bool same_range(const TongueKey& k) const noexcept { return scope == k.scope && lo == k.lo && hi == k.hi; }
    bool operator==(const TongueKey& o) const noexcept {
        return same_range(o) && ease == o.ease &&
               time == o.time && interp == o.interp && value == o.value;
    }
    bool operator!=(const TongueKey& o) const noexcept { return !(*this == o); }
};

struct TongueSpan {
    uint32_t id{};
    int channel{};
    float tIn{};
    float tStart{};
    float tEnd{};
    float tOut{};
    float target{};

    bool operator==(const TongueSpan& o) const noexcept {
        return id == o.id && channel == o.channel &&
               tIn == o.tIn && tStart == o.tStart && tEnd == o.tEnd && tOut == o.tOut &&
               target == o.target;
    }
    bool operator!=(const TongueSpan& o) const noexcept { return !(*this == o); }
};

struct TongueChannelTrack {
    std::vector<TongueKey> keys;
    std::vector<TongueSpan> spans;

    bool empty() const noexcept { return keys.empty() && spans.empty(); }
    bool operator==(const TongueChannelTrack& o) const noexcept { return keys == o.keys && spans == o.spans; }
    bool operator!=(const TongueChannelTrack& o) const noexcept { return !(*this == o); }
};

// Stage 2B: Stage Camera Track (Offset on base camera OR Absolute stage-space camera).
enum class CameraMode : uint8_t { Offset = 0, Absolute = 1 };

inline const char* camera_mode_token(CameraMode m) noexcept {
    return m == CameraMode::Absolute ? "ABS" : "OFFSET";
}
inline bool parse_camera_mode_token(std::string_view tok, CameraMode& out) noexcept {
    if (tok == "OFFSET") { out = CameraMode::Offset; return true; }
    if (tok == "ABS")    { out = CameraMode::Absolute; return true; }
    return false;
}

inline constexpr float kMinCameraAbsDistance = 10.001f;
inline constexpr float kCameraFloorClearanceCm = 18.f;

struct CameraKey {
    float time{};
    Interp interp{Interp::Smooth};
    CameraMode mode{CameraMode::Offset};
    V3 pos{};            // Offset: (screenRight, lookForward, worldUp) cm; Absolute: stage target (x,y,z) cm
    float distance{};    // Offset: delta cm (+ pulls back); Absolute: >10 cm orbit distance
    float pitch{};       // deg (Offset: delta; Absolute: [-89, 89] looking pitch)
    float yaw{};         // deg (Offset: delta; Absolute: yaw=0 along +X, front audience=180)
    float roll{};        // deg (UE LH roll, same sign as out7[5])
    float fov{};         // deg (Offset: delta HFOV; Absolute: [16, 120] HFOV)
    float blendWeight{1.f};

    int scope{}; // 0 legacy/whole, 1 shot, 2 explicit A-B
    float lo{},hi{};
    std::array<CameraEase,8> ease{};
    bool covers(float t) const noexcept {return !scope||(t>=lo&&t<=hi);}
    bool same_range(const CameraKey& k) const noexcept {return scope==k.scope&&lo==k.lo&&hi==k.hi;}
    bool operator==(const CameraKey& o) const noexcept {
        return same_range(o) && ease==o.ease && time == o.time && interp == o.interp && mode == o.mode &&
               pos.x == o.pos.x && pos.y == o.pos.y && pos.z == o.pos.z &&
               distance == o.distance && pitch == o.pitch && yaw == o.yaw &&
               roll == o.roll && fov == o.fov && blendWeight == o.blendWeight;
    }
    bool operator!=(const CameraKey& o) const noexcept { return !(*this == o); }
};

inline bool sanitize_camera_key(CameraKey& k) noexcept {
    if(k.scope<0||k.scope>2||!std::isfinite(k.lo)||!std::isfinite(k.hi)||k.lo<0.f||(k.scope&&k.hi<k.lo)||!k.covers(k.time))return false;
    for(const auto& c:k.ease)if(!c.valid())return false;
    if (!std::isfinite(k.time) || k.time < 0.f || !wuwa_live_pose::finite(k.pos) ||
        !std::isfinite(k.distance) || !std::isfinite(k.pitch) || !std::isfinite(k.yaw) ||
        !std::isfinite(k.roll) || !std::isfinite(k.fov) || !std::isfinite(k.blendWeight))
        return false;
    k.blendWeight = std::clamp(k.blendWeight, 0.f, 1.f);
    k.roll = std::clamp(std::remainder(k.roll, 360.f), -180.f, 180.f);
    k.yaw = std::remainder(k.yaw, 360.f);
    if (k.mode == CameraMode::Absolute) {
        if (k.distance <= 10.f) k.distance = kMinCameraAbsDistance;
        k.distance = std::clamp(k.distance, kMinCameraAbsDistance, 8000.f);
        k.pitch = std::clamp(k.pitch, -89.f, 89.f);
        k.fov = std::clamp(k.fov, 16.f, 120.f);
        k.pos.x = std::clamp(k.pos.x, -20000.f, 20000.f);
        k.pos.y = std::clamp(k.pos.y, -20000.f, 20000.f);
        k.pos.z = std::clamp(k.pos.z, -5000.f, 10000.f);
    } else {
        k.pos.x = std::clamp(k.pos.x, -2000.f, 2000.f);
        k.pos.y = std::clamp(k.pos.y, -2000.f, 2000.f);
        k.pos.z = std::clamp(k.pos.z, -2000.f, 2000.f);
        k.distance = std::clamp(k.distance, -2000.f, 4000.f);
        k.pitch = std::clamp(k.pitch, -89.f, 89.f);
        k.fov = std::clamp(k.fov, -60.f, 80.f);
    }
    return true;
}

struct CameraSpan {
    uint32_t id{};
    CameraMode mode{CameraMode::Offset};
    float tIn{};
    float tStart{};
    float tEnd{};
    float tOut{};
    V3 pos{};
    float distance{};
    float pitch{};
    float yaw{};
    float roll{};
    float fov{};
    float blendWeight{1.f};
    bool hardCut{};

    bool operator==(const CameraSpan& o) const noexcept {
        return id == o.id && mode == o.mode &&
               tIn == o.tIn && tStart == o.tStart && tEnd == o.tEnd && tOut == o.tOut &&
               pos.x == o.pos.x && pos.y == o.pos.y && pos.z == o.pos.z &&
               distance == o.distance && pitch == o.pitch && yaw == o.yaw &&
               roll == o.roll && fov == o.fov && blendWeight == o.blendWeight &&
               hardCut == o.hardCut;
    }
    bool operator!=(const CameraSpan& o) const noexcept { return !(*this == o); }
};

inline bool sanitize_camera_span(CameraSpan& sp) noexcept {
    if (!std::isfinite(sp.tIn) || !std::isfinite(sp.tStart) || !std::isfinite(sp.tEnd) || !std::isfinite(sp.tOut))
        return false;
    if (sp.tIn < 0.f || sp.tIn > sp.tStart + 1e-5f || sp.tStart > sp.tEnd + 1e-5f || sp.tEnd > sp.tOut + 1e-5f)
        return false;
    CameraKey tmp{};
    tmp.time = sp.tStart; tmp.mode = sp.mode; tmp.pos = sp.pos; tmp.distance = sp.distance;
    tmp.pitch = sp.pitch; tmp.yaw = sp.yaw; tmp.roll = sp.roll; tmp.fov = sp.fov;
    tmp.blendWeight = sp.blendWeight;
    if (!sanitize_camera_key(tmp)) return false;
    sp.pos = tmp.pos; sp.distance = tmp.distance; sp.pitch = tmp.pitch;
    sp.yaw = tmp.yaw; sp.roll = tmp.roll; sp.fov = tmp.fov; sp.blendWeight = tmp.blendWeight;
    return true;
}

struct PoseKey {
    float time{};
    Interp interp{Interp::Smooth};
    V3 value{}; // Joint 0..51: local Euler deg (x,y,z); Root 52..55: scalar in value.x
    int scope{}; // 0 whole song (legacy), 1 shot, 2 explicit A-B
    float lo{}, hi{};
    KeyEase ease{};

    bool covers(float t) const noexcept { return !scope || (t >= lo && t <= hi); }
    bool same_range(const PoseKey& k) const noexcept { return scope == k.scope && lo == k.lo && hi == k.hi; }
    bool operator==(const PoseKey& o) const noexcept {
        return same_range(o) && ease == o.ease &&
               time == o.time && interp == o.interp &&
               value.x == o.value.x && value.y == o.value.y && value.z == o.value.z;
    }
    bool operator!=(const PoseKey& o) const noexcept { return !(*this == o); }
};

struct PoseSpan {
    uint32_t id{};
    int channel{};
    float tIn{};
    float tStart{};
    float tEnd{};
    float tOut{};
    V3 target{};

    bool operator==(const PoseSpan& o) const noexcept {
        return id == o.id && channel == o.channel &&
               tIn == o.tIn && tStart == o.tStart && tEnd == o.tEnd && tOut == o.tOut &&
               target.x == o.target.x && target.y == o.target.y && target.z == o.target.z;
    }
    bool operator!=(const PoseSpan& o) const noexcept { return !(*this == o); }
};

struct PoseChannelTrack {
    std::vector<PoseKey> keys;
    std::vector<PoseSpan> spans;

    bool empty() const noexcept { return keys.empty() && spans.empty(); }
    bool operator==(const PoseChannelTrack& o) const noexcept { return keys == o.keys && spans == o.spans; }
    bool operator!=(const PoseChannelTrack& o) const noexcept { return !(*this == o); }
};

struct ActorTracks {
    int authoredModel{-1};
    bool poseEnabled{true};
    bool faceEnabled{true};
    bool magnetEnabled[2]{true, true}; // [0]=L hand, [1]=R hand
    std::array<PoseChannelTrack, kNumPoseChannels> pose{};
    std::array<FaceChannelTrack, kFaceChannels> face{};
    std::array<TongueChannelTrack, kTongueChannels> tongue{};

    bool has_pose_keys_or_spans() const noexcept {
        for (const auto& tr : pose) if (!tr.empty()) return true;
        return false;
    }
    bool has_face_keys_or_spans() const noexcept {
        for (const auto& tr : face) if (!tr.empty()) return true;
        return false;
    }
    bool has_tongue_keys_or_spans() const noexcept {
        for (const auto& tr : tongue) if (!tr.empty()) return true;
        return false;
    }
    bool empty() const noexcept {
        return poseEnabled && faceEnabled && magnetEnabled[0] && magnetEnabled[1] &&
               !has_pose_keys_or_spans() && !has_face_keys_or_spans() && !has_tongue_keys_or_spans();
    }
    bool operator==(const ActorTracks& o) const noexcept {
        return authoredModel == o.authoredModel &&
               poseEnabled == o.poseEnabled &&
               faceEnabled == o.faceEnabled &&
               magnetEnabled[0] == o.magnetEnabled[0] &&
               magnetEnabled[1] == o.magnetEnabled[1] &&
               pose == o.pose &&
               face == o.face &&
               tongue == o.tongue;
    }
    bool operator!=(const ActorTracks& o) const noexcept { return !(*this == o); }
};

inline bool valid_edit_id(std::string_view id) noexcept {
    if (id.size() != 16) return false;
    for (const char c : id) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

inline std::string generate_edit_id() {
    static std::atomic<uint64_t> counter{1};
    std::random_device rd;
    uint64_t hi = (uint64_t(rd()) << 32) ^ uint64_t(rd());
    const uint64_t now = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const uint64_t seq = counter.fetch_add(1, std::memory_order_relaxed);
    uint64_t v = hi ^ (now * 0x9e3779b97f4a7c15ull) ^ (seq * 0xbf58476d1ce4e5b9ull);
    v ^= v >> 30; v *= 0xbf58476d1ce4e5b9ull;
    v ^= v >> 27; v *= 0x94d049bb133111ebull;
    v ^= v >> 31;
    char buf[17]{};
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
    return std::string(buf, 16);
}

inline std::string channel_token(int ch) {
    if (is_joint_channel(ch)) return "J" + std::to_string(ch);
    if (ch == kChRootX) return "ROOT_X";
    if (ch == kChRootY) return "ROOT_Y";
    if (ch == kChRootZ) return "ROOT_Z";
    if (ch == kChRootYaw) return "ROOT_YAW";
    return {};
}

inline int parse_channel_token(std::string_view tok) noexcept {
    if (tok == "ROOT_X") return kChRootX;
    if (tok == "ROOT_Y") return kChRootY;
    if (tok == "ROOT_Z") return kChRootZ;
    if (tok == "ROOT_YAW") return kChRootYaw;
    if (tok.size() >= 2 && tok[0] == 'J') {
        int val = 0;
        for (size_t i = 1; i < tok.size(); ++i) {
            if (tok[i] < '0' || tok[i] > '9') return -1;
            val = val * 10 + (tok[i] - '0');
            if (val >= kPoseJoints) return -1;
        }
        return val;
    }
    return -1;
}

inline const char* interp_token(Interp i) noexcept {
    switch (i) {
    case Interp::Smooth: return "SMOOTH";
    case Interp::Linear: return "LINEAR";
    case Interp::Step:   return "STEP";
    default:             return "SMOOTH";
    }
}

inline bool parse_interp_token(std::string_view tok, Interp& out) noexcept {
    if (tok == "SMOOTH") { out = Interp::Smooth; return true; }
    if (tok == "LINEAR") { out = Interp::Linear; return true; }
    if (tok == "STEP")   { out = Interp::Step;   return true; }
    return false;
}

inline bool sanitize_channel_value(int ch, V3& v) noexcept {
    if (!wuwa_live_pose::finite(v)) return false;
    if (is_joint_channel(ch)) {
        v.x = std::clamp(v.x, -180.f, 180.f);
        v.y = std::clamp(v.y, -180.f, 180.f);
        v.z = std::clamp(v.z, -180.f, 180.f);
        return true;
    }
    if (is_root_pos_channel(ch)) {
        v.x = std::clamp(v.x, -kMaxRootPosCm, kMaxRootPosCm);
        v.y = 0.f; v.z = 0.f;
        return true;
    }
    if (is_root_yaw_channel(ch)) {
        v.x = std::clamp(v.x, -180.f, 180.f);
        v.y = 0.f; v.z = 0.f;
        return true;
    }
    return false;
}

struct TimelineEdit {
    uint32_t formatVersion{1};
    uint64_t saveGen{0};
    bool cameraEnabled{true};
    bool readOnlyUnsupported{false};
    std::string unsupportedReason;
    uint32_t nextSpanId{1};
    uint32_t nextContactId{1};
    uint32_t nextFaceSpanId{1};
    uint32_t nextTongueSpanId{1};
    uint32_t nextCameraSpanId{1};
    std::array<ActorTracks, kMaxActors> actors{};
    std::vector<ContactLock> contacts;
    std::vector<CameraKey> cameraKeys;
    std::vector<CameraSpan> cameraSpans;

    bool empty() const noexcept {
        if (!cameraEnabled || readOnlyUnsupported || !contacts.empty() || !cameraKeys.empty() || !cameraSpans.empty()) return false;
        for (const auto& a : actors) if (!a.empty()) return false;
        return true;
    }

    bool content_equals(const TimelineEdit& o) const noexcept {
        return cameraEnabled == o.cameraEnabled &&
               readOnlyUnsupported == o.readOnlyUnsupported &&
               actors == o.actors &&
               contacts == o.contacts &&
               cameraKeys == o.cameraKeys &&
               cameraSpans == o.cameraSpans;
    }
    bool operator==(const TimelineEdit& o) const noexcept { return content_equals(o); }
    bool operator!=(const TimelineEdit& o) const noexcept { return !(*this == o); }

    void remove_actor(int idx) {
        if (idx < 0 || idx >= kMaxActors) return;
        for (int k = idx; k + 1 < kMaxActors; ++k) actors[size_t(k)] = actors[size_t(k + 1)];
        actors[size_t(kMaxActors - 1)] = ActorTracks{};
        contacts.erase(std::remove_if(contacts.begin(), contacts.end(), [idx](const ContactLock& c) {
            return c.sourceActor == idx || (c.targetType == ContactTargetType::ActorAnchor && c.targetActor == idx);
        }), contacts.end());
        for (auto& c : contacts) {
            if (c.sourceActor > idx) --c.sourceActor;
            if (c.targetType == ContactTargetType::ActorAnchor && c.targetActor > idx) --c.targetActor;
        }
    }

    void duplicate_actor(int srcIdx, int dstIdx) {
        if (srcIdx < 0 || srcIdx >= kMaxActors || dstIdx < 0 || dstIdx >= kMaxActors || srcIdx == dstIdx) return;
        actors[size_t(dstIdx)] = actors[size_t(srcIdx)];
    }

    void clear_actor_pose(int idx) {
        if (idx < 0 || idx >= kMaxActors) return;
        for (auto& tr : actors[size_t(idx)].pose) {
            tr.keys.clear();
            tr.spans.clear();
        }
    }

    void clear_actor_face(int idx) {
        if (idx < 0 || idx >= kMaxActors) return;
        for (auto& tr : actors[size_t(idx)].face) {
            tr.keys.clear();
            tr.spans.clear();
        }
    }

    void clear_actor_tongue(int idx) {
        if (idx < 0 || idx >= kMaxActors) return;
        for (auto& tr : actors[size_t(idx)].tongue) {
            tr.keys.clear();
            tr.spans.clear();
        }
    }

    bool has_actor_tongue_edits(int slot) const noexcept {
        if (slot < 0 || slot >= kMaxActors) return false;
        const auto& a = actors[size_t(slot)];
        return a.faceEnabled && a.has_tongue_keys_or_spans();
    }

    bool set_tongue_key(int slot, int ch, float time, float value, Interp interp = Interp::Smooth,
                        int scope = 0, float lo = 0.f, float hi = 0.f, const KeyEase* ease = nullptr) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch)) return false;
        if (!std::isfinite(value)) return false;
        const KeyEase useEase = ease ? *ease : KeyEase{};
        if (!valid_key_scope_and_ease(scope, time, lo, hi, useEase)) return false;
        if (scope == 0) lo = hi = 0.f;
        value = clamp_tongue_value(ch, value);
        auto& keys = actors[size_t(slot)].tongue[size_t(ch)].keys;
        for (auto& k : keys) {
            if (k.scope == scope && k.lo == lo && k.hi == hi && std::abs(k.time - time) <= kKeyMergeEps) {
                k.time = time; k.interp = interp; k.value = value;
                if (ease) k.ease = *ease;
                std::sort(keys.begin(), keys.end(), key_sort_less<TongueKey>);
                return true;
            }
        }
        keys.push_back({time, interp, value, scope, lo, hi, useEase});
        std::sort(keys.begin(), keys.end(), key_sort_less<TongueKey>);
        return true;
    }

    bool remove_tongue_key(int slot, int ch, float time) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].tongue[size_t(ch)].keys;
        auto it = std::find_if(keys.begin(), keys.end(), [time](const TongueKey& k) {
            return std::abs(k.time - time) <= kKeyMergeEps;
        });
        if (it == keys.end()) return false;
        keys.erase(it);
        return true;
    }

    bool remove_tongue_key_at(int slot, int ch, size_t index) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].tongue[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }

    bool move_tongue_key(int slot, int ch, size_t index, float newTime) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch)) return false;
        if (!std::isfinite(newTime) || newTime < 0.f) return false;
        auto& keys = actors[size_t(slot)].tongue[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        TongueKey moved = keys[index];
        if (!moved.covers(newTime)) return false;
        moved.time = newTime;
        keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));
        return set_tongue_key(slot, ch, moved.time, moved.value, moved.interp, moved.scope, moved.lo, moved.hi, &moved.ease);
    }

    bool set_tongue_key_interp(int slot, int ch, size_t index, Interp interp) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].tongue[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys[index].interp = interp;
        return true;
    }

    bool set_tongue_key_ease(int slot, int ch, size_t index, KeyEase ease) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch) || !ease.valid()) return false;
        auto& keys = actors[size_t(slot)].tongue[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys[index].ease = ease;
        return true;
    }

    const TongueSpan* find_tongue_span_at(int slot, int ch, float time) const {
        if (slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch)) return nullptr;
        for (const auto& sp : actors[size_t(slot)].tongue[size_t(ch)].spans) {
            if (time < sp.tIn - 1e-4f) break;
            if (time <= sp.tOut + 1e-4f) return &sp;
        }
        return nullptr;
    }
    TongueSpan* find_tongue_span_at(int slot, int ch, float time) {
        return const_cast<TongueSpan*>(static_cast<const TimelineEdit&>(*this).find_tongue_span_at(slot, ch, time));
    }

    uint32_t insert_tongue_span_range(int slot, int ch, float tIn, float tStart, float tEnd, float tOut,
                                      float duration, float target, bool clampToGap = false,
                                      float anchorTime = -1.f, uint32_t* conflictId = nullptr) {
        if (conflictId) *conflictId = 0;
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch) ||
            !std::isfinite(duration) || duration <= 0.f || !std::isfinite(anchorTime) || !std::isfinite(target))
            return 0;
        target = clamp_tongue_value(ch, target);
        for (float* tm : {&tIn, &tStart, &tEnd, &tOut}) {
            if (!std::isfinite(*tm)) return 0;
            *tm = std::clamp(*tm, 0.f, duration);
        }
        auto& spans = actors[size_t(slot)].tongue[size_t(ch)].spans;
        const float anchor = anchorTime >= 0.f ? (std::min)(anchorTime, duration) : tStart * .5f + tEnd * .5f;
        float lo = 0.f, hi = duration;
        for (const auto& existing : spans) {
            if (existing.tOut <= anchor + 1e-5f) lo = (std::max)(lo, existing.tOut);
            else if (existing.tIn >= anchor - 1e-5f) hi = (std::min)(hi, existing.tIn);
            else { if (conflictId) *conflictId = existing.id; return 0; }
        }
        if (clampToGap) {
            tIn = std::clamp(tIn, lo, hi);
            tStart = std::clamp(tStart, lo, hi);
            tEnd = std::clamp(tEnd, lo, hi);
            tOut = std::clamp(tOut, lo, hi);
        }
        if (tIn > tStart) tIn = tStart;
        if (tEnd < tStart) tEnd = tStart;
        if (tOut < tEnd) tOut = tEnd;
        if (tOut - tIn < 1e-4f) return 0;
        for (const auto& existing : spans) {
            if (tIn < existing.tOut - 1e-5f && existing.tIn < tOut - 1e-5f) {
                if (conflictId) *conflictId = existing.id;
                return 0;
            }
        }
        const uint32_t id = nextTongueSpanId++;
        spans.push_back({id, ch, tIn, tStart, tEnd, tOut, target});
        std::sort(spans.begin(), spans.end(), [](const TongueSpan& a, const TongueSpan& b) { return a.tIn < b.tIn; });
        return id;
    }

    bool update_tongue_span_target(int slot, int ch, uint32_t spanId, float target) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch) || !std::isfinite(target))
            return false;
        for (auto& sp : actors[size_t(slot)].tongue[size_t(ch)].spans) {
            if (sp.id == spanId) { sp.target = clamp_tongue_value(ch, target); return true; }
        }
        return false;
    }

    bool remove_tongue_span(int slot, int ch, uint32_t spanId) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_tongue_channel(ch)) return false;
        auto& spans = actors[size_t(slot)].tongue[size_t(ch)].spans;
        auto it = std::find_if(spans.begin(), spans.end(), [spanId](const TongueSpan& sp) { return sp.id == spanId; });
        if (it == spans.end()) return false;
        spans.erase(it);
        return true;
    }

    // Stage 2B: Camera track mutations (keys + local CameraSpans)
    bool has_camera_edits() const noexcept {
        return cameraEnabled && (!cameraKeys.empty() || !cameraSpans.empty());
    }

    bool set_camera_key(CameraKey key) {
        if (readOnlyUnsupported || !sanitize_camera_key(key)) return false;
        if (key.scope == 0) key.lo = key.hi = 0.f;
        for (auto& k : cameraKeys) {
            if (k.same_range(key) && std::abs(k.time - key.time) <= kKeyMergeEps) {
                k = key;
                std::sort(cameraKeys.begin(), cameraKeys.end(), key_sort_less<CameraKey>);
                return true;
            }
        }
        cameraKeys.push_back(key);
        std::sort(cameraKeys.begin(), cameraKeys.end(), key_sort_less<CameraKey>);
        return true;
    }

    bool remove_camera_key(float time) {
        if (readOnlyUnsupported || !std::isfinite(time)) return false;
        auto it = std::find_if(cameraKeys.begin(), cameraKeys.end(), [time](const CameraKey& k) {
            return std::abs(k.time - time) <= kKeyMergeEps;
        });
        if (it == cameraKeys.end()) return false;
        cameraKeys.erase(it);
        return true;
    }

    bool remove_camera_key_at(size_t index) {
        if (readOnlyUnsupported || index >= cameraKeys.size()) return false;
        cameraKeys.erase(cameraKeys.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }

    bool move_camera_key(size_t index, float newTime) {
        if (readOnlyUnsupported || index >= cameraKeys.size() || !std::isfinite(newTime) || newTime < 0.f) return false;
        CameraKey moved = cameraKeys[index];
        if(!moved.covers(newTime))return false;
        moved.time = newTime;
        cameraKeys.erase(cameraKeys.begin() + static_cast<std::ptrdiff_t>(index));
        return set_camera_key(moved);
    }

    bool set_camera_key_interp(size_t index, Interp interp) {
        if (readOnlyUnsupported || index >= cameraKeys.size()) return false;
        cameraKeys[index].interp = interp;
        return true;
    }

    bool set_camera_key_mode(size_t index, CameraMode mode) {
        if (readOnlyUnsupported || index >= cameraKeys.size()) return false;
        cameraKeys[index].mode = mode;
        sanitize_camera_key(cameraKeys[index]);
        return true;
    }

    void clear_camera_keys() {
        if (readOnlyUnsupported) return;
        cameraKeys.clear();
        cameraSpans.clear();
    }

    const CameraSpan* find_camera_span_at(float time) const {
        for (const auto& sp : cameraSpans) {
            if (time < sp.tIn - 1e-4f) break;
            if (time <= sp.tOut + 1e-4f) return &sp;
        }
        return nullptr;
    }
    CameraSpan* find_camera_span_at(float time) {
        return const_cast<CameraSpan*>(static_cast<const TimelineEdit&>(*this).find_camera_span_at(time));
    }
    const CameraSpan* find_camera_span_by_id(uint32_t spanId) const {
        for (const auto& sp : cameraSpans) if (sp.id == spanId) return &sp;
        return nullptr;
    }
    CameraSpan* find_camera_span_by_id(uint32_t spanId) {
        return const_cast<CameraSpan*>(static_cast<const TimelineEdit&>(*this).find_camera_span_by_id(spanId));
    }

    uint32_t insert_camera_span_range(float tIn, float tStart, float tEnd, float tOut, float duration,
                                      CameraSpan spec, bool clampToGap = false, float anchorTime = -1.f,
                                      uint32_t* conflictId = nullptr) {
        if (conflictId) *conflictId = 0;
        if (readOnlyUnsupported || !std::isfinite(duration) || duration <= 0.f || !std::isfinite(anchorTime))
            return 0;
        for (float* tm : {&tIn, &tStart, &tEnd, &tOut}) {
            if (!std::isfinite(*tm)) return 0;
            *tm = std::clamp(*tm, 0.f, duration);
        }
        const float anchor = anchorTime >= 0.f ? (std::min)(anchorTime, duration) : tStart * .5f + tEnd * .5f;
        float lo = 0.f, hi = duration;
        for (const auto& existing : cameraSpans) {
            if (existing.tOut <= anchor + 1e-5f) lo = (std::max)(lo, existing.tOut);
            else if (existing.tIn >= anchor - 1e-5f) hi = (std::min)(hi, existing.tIn);
            else { if (conflictId) *conflictId = existing.id; return 0; }
        }
        if (clampToGap) {
            tIn = std::clamp(tIn, lo, hi);
            tStart = std::clamp(tStart, lo, hi);
            tEnd = std::clamp(tEnd, lo, hi);
            tOut = std::clamp(tOut, lo, hi);
        }
        if (tIn > tStart) tIn = tStart;
        if (tEnd < tStart) tEnd = tStart;
        if (tOut < tEnd) tOut = tEnd;
        if (tOut - tIn < 1e-4f) return 0;
        for (const auto& existing : cameraSpans) {
            if (tIn < existing.tOut - 1e-5f && existing.tIn < tOut - 1e-5f) {
                if (conflictId) *conflictId = existing.id;
                return 0;
            }
        }
        spec.id = nextCameraSpanId++;
        spec.tIn = tIn; spec.tStart = tStart; spec.tEnd = tEnd; spec.tOut = tOut;
        if (!sanitize_camera_span(spec)) return 0;
        cameraSpans.push_back(spec);
        std::sort(cameraSpans.begin(), cameraSpans.end(),
                  [](const CameraSpan& a, const CameraSpan& b) { return a.tIn < b.tIn; });
        return spec.id;
    }

    bool update_camera_span(uint32_t spanId, CameraSpan spec) {
        if (readOnlyUnsupported) return false;
        auto* sp = find_camera_span_by_id(spanId);
        if (!sp) return false;
        spec.id = sp->id;
        spec.tIn = sp->tIn; spec.tStart = sp->tStart; spec.tEnd = sp->tEnd; spec.tOut = sp->tOut;
        if (!sanitize_camera_span(spec)) return false;
        *sp = spec;
        return true;
    }

    bool reshape_camera_span(uint32_t spanId, float tIn, float tStart, float tEnd, float tOut,
                             float duration, uint32_t* conflictId = nullptr) {
        if (conflictId) *conflictId = 0;
        if (readOnlyUnsupported || !std::isfinite(duration) || duration <= 0.f) return false;
        auto* sp = find_camera_span_by_id(spanId);
        if (!sp) return false;
        for (float* tm : {&tIn, &tStart, &tEnd, &tOut}) {
            if (!std::isfinite(*tm)) return false;
            *tm = std::clamp(*tm, 0.f, duration);
        }
        if (tIn > tStart) tIn = tStart;
        if (tEnd < tStart) tEnd = tStart;
        if (tOut < tEnd) tOut = tEnd;
        if (tOut - tIn < 1e-4f) return false;
        for (const auto& existing : cameraSpans) {
            if (existing.id == spanId) continue;
            if (tIn < existing.tOut - 1e-5f && existing.tIn < tOut - 1e-5f) {
                if (conflictId) *conflictId = existing.id;
                return false;
            }
        }
        sp->tIn = tIn; sp->tStart = tStart; sp->tEnd = tEnd; sp->tOut = tOut;
        std::sort(cameraSpans.begin(), cameraSpans.end(),
                  [](const CameraSpan& a, const CameraSpan& b) { return a.tIn < b.tIn; });
        return true;
    }

    bool remove_camera_span(uint32_t spanId) {
        if (readOnlyUnsupported) return false;
        auto it = std::find_if(cameraSpans.begin(), cameraSpans.end(),
                               [spanId](const CameraSpan& sp) { return sp.id == spanId; });
        if (it == cameraSpans.end()) return false;
        cameraSpans.erase(it);
        return true;
    }

    bool has_actor_face_edits(int slot) const noexcept {
        if (slot < 0 || slot >= kMaxActors) return false;
        const auto& a = actors[size_t(slot)];
        return a.faceEnabled && a.has_face_keys_or_spans();
    }

    bool set_face_key(int slot, int ch, float time, FaceMode mode, float value,
                      float overrideAlpha = 1.f, Interp interp = Interp::Smooth,
                      int scope = 0, float lo = 0.f, float hi = 0.f, const KeyEase* ease = nullptr) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return false;
        if (!std::isfinite(value) || !std::isfinite(overrideAlpha)) return false;
        const KeyEase useEase = ease ? *ease : KeyEase{};
        if (!valid_key_scope_and_ease(scope, time, lo, hi, useEase)) return false;
        if (scope == 0) lo = hi = 0.f;
        value = std::clamp(value, 0.f, 1.f);
        overrideAlpha = std::clamp(overrideAlpha, 0.f, 1.f);
        auto& keys = actors[size_t(slot)].face[size_t(ch)].keys;
        for (auto& k : keys) {
            if (k.scope == scope && k.lo == lo && k.hi == hi && std::abs(k.time - time) <= kKeyMergeEps) {
                k.time = time;
                k.interp = interp;
                k.mode = mode;
                k.value = value;
                k.overrideAlpha = overrideAlpha;
                if (ease) k.ease = *ease;
                std::sort(keys.begin(), keys.end(), key_sort_less<FaceKey>);
                return true;
            }
        }
        keys.push_back({time, interp, mode, value, overrideAlpha, scope, lo, hi, useEase});
        std::sort(keys.begin(), keys.end(), key_sort_less<FaceKey>);
        return true;
    }

    bool remove_face_key(int slot, int ch, float time) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].face[size_t(ch)].keys;
        auto it = std::find_if(keys.begin(), keys.end(), [time](const FaceKey& k) {
            return std::abs(k.time - time) <= kKeyMergeEps;
        });
        if (it == keys.end()) return false;
        keys.erase(it);
        return true;
    }

    bool remove_face_key_at(int slot, int ch, size_t index) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].face[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }

    bool move_face_key(int slot, int ch, size_t index, float newTime) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return false;
        if (!std::isfinite(newTime) || newTime < 0.f) return false;
        auto& keys = actors[size_t(slot)].face[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        FaceKey moved = keys[index];
        if (!moved.covers(newTime)) return false;
        moved.time = newTime;
        keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));
        return set_face_key(slot, ch, moved.time, moved.mode, moved.value, moved.overrideAlpha,
                            moved.interp, moved.scope, moved.lo, moved.hi, &moved.ease);
    }

    bool set_face_key_interp(int slot, int ch, size_t index, Interp interp) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].face[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys[index].interp = interp;
        return true;
    }

    bool set_face_key_ease(int slot, int ch, size_t index, KeyEase ease) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch) || !ease.valid()) return false;
        auto& keys = actors[size_t(slot)].face[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys[index].ease = ease;
        return true;
    }

    bool set_face_key_mode(int slot, int ch, size_t index, FaceMode mode, float alpha = -1.f) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].face[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys[index].mode = mode;
        if (alpha >= 0.f && std::isfinite(alpha)) keys[index].overrideAlpha = std::clamp(alpha, 0.f, 1.f);
        return true;
    }

    const FaceSpan* find_face_span_at(int slot, int ch, float time) const {
        if (slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return nullptr;
        for (const auto& sp : actors[size_t(slot)].face[size_t(ch)].spans) {
            if (time < sp.tIn - 1e-4f) break;
            if (time <= sp.tOut + 1e-4f) return &sp;
        }
        return nullptr;
    }
    FaceSpan* find_face_span_at(int slot, int ch, float time) {
        return const_cast<FaceSpan*>(static_cast<const TimelineEdit&>(*this).find_face_span_at(slot, ch, time));
    }
    const FaceSpan* find_face_span_by_id(int slot, int ch, uint32_t spanId) const {
        if (slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return nullptr;
        for (const auto& sp : actors[size_t(slot)].face[size_t(ch)].spans)
            if (sp.id == spanId) return &sp;
        return nullptr;
    }
    FaceSpan* find_face_span_by_id(int slot, int ch, uint32_t spanId) {
        return const_cast<FaceSpan*>(static_cast<const TimelineEdit&>(*this).find_face_span_by_id(slot, ch, spanId));
    }

    uint32_t insert_face_span_range(int slot, int ch, float tIn, float tStart, float tEnd, float tOut,
                                    float duration, FaceMode mode, float target, float overrideAlpha = 1.f,
                                    bool clampToGap = false, float anchorTime = -1.f, uint32_t* conflictId = nullptr) {
        if (conflictId) *conflictId = 0;
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch) ||
            !std::isfinite(duration) || duration <= 0.f || !std::isfinite(anchorTime) ||
            !std::isfinite(target) || !std::isfinite(overrideAlpha)) return 0;
        target = std::clamp(target, 0.f, 1.f);
        overrideAlpha = std::clamp(overrideAlpha, 0.f, 1.f);
        for (float* tm : {&tIn, &tStart, &tEnd, &tOut}) {
            if (!std::isfinite(*tm)) return 0;
            *tm = std::clamp(*tm, 0.f, duration);
        }
        auto& spans = actors[size_t(slot)].face[size_t(ch)].spans;
        const float anchor = anchorTime >= 0.f ? (std::min)(anchorTime, duration) : tStart * .5f + tEnd * .5f;
        if (clampToGap) {
            for (const auto& s : spans) {
                if (s.tOut <= anchor) tIn = (std::max)(tIn, s.tOut);
                else if (s.tIn >= anchor) { tOut = (std::min)(tOut, s.tIn); break; }
                else { if (conflictId) *conflictId = s.id; return 0; }
            }
            if (tOut - tIn < (std::min)(.02f, duration)) return 0;
        }
        if (tOut <= tIn || !nextFaceSpanId) return 0;
        tStart = std::clamp(tStart, tIn, tOut);
        tEnd = std::clamp(tEnd, tStart, tOut);
        if (clampToGap && anchorTime >= 0.f) {
            if (anchor < tIn || anchor > tOut) return 0;
            tStart = (std::min)(tStart, anchor);
            tEnd = (std::max)(tEnd, anchor);
        }
        for (const auto& s : spans) {
            if (tIn < s.tOut - 1e-5f && s.tIn < tOut - 1e-5f) {
                if (conflictId) *conflictId = s.id;
                return 0;
            }
        }
        const uint32_t id = nextFaceSpanId++;
        const auto pos = std::lower_bound(spans.begin(), spans.end(), tIn,
            [](const FaceSpan& s, float tm) { return s.tIn < tm; });
        spans.insert(pos, FaceSpan{id, ch, mode, tIn, tStart, tEnd, tOut, target, overrideAlpha});
        return id;
    }

    bool update_face_span_target(int slot, int ch, uint32_t spanId, FaceMode mode, float target,
                                 float overrideAlpha, float ensureHoldTime = -1.f) {
        auto* sp = find_face_span_by_id(slot, ch, spanId);
        if (readOnlyUnsupported || !sp || !std::isfinite(target) || !std::isfinite(overrideAlpha) ||
            !std::isfinite(ensureHoldTime)) return false;
        sp->mode = mode;
        sp->target = std::clamp(target, 0.f, 1.f);
        sp->overrideAlpha = std::clamp(overrideAlpha, 0.f, 1.f);
        if (ensureHoldTime >= sp->tIn && ensureHoldTime <= sp->tOut) {
            sp->tStart = (std::min)(sp->tStart, ensureHoldTime);
            sp->tEnd = (std::max)(sp->tEnd, ensureHoldTime);
        }
        return true;
    }

    void face_span_bounds(int slot, const FaceSpan& sp, float& left, float& right) const {
        if (slot < 0 || slot >= kMaxActors || !is_valid_face_channel(sp.channel)) return;
        const auto& spans = actors[size_t(slot)].face[size_t(sp.channel)].spans;
        const auto it = std::find_if(spans.begin(), spans.end(), [&](const FaceSpan& s) { return s.id == sp.id; });
        if (it == spans.end()) return;
        if (it != spans.begin()) left = (std::max)(left, (it - 1)->tOut);
        if (it + 1 != spans.end()) right = (std::min)(right, (it + 1)->tIn);
    }

    bool reshape_face_span_io(int slot, int ch, uint32_t spanId, float newIn, float newOut,
                              float fadeInSec, float fadeOutSec, float duration) {
        auto* sp = find_face_span_by_id(slot, ch, spanId);
        if (readOnlyUnsupported || !sp || !std::isfinite(newIn) || !std::isfinite(newOut) ||
            !std::isfinite(fadeInSec) || !std::isfinite(fadeOutSec) || !std::isfinite(duration) || duration <= 0.f) return false;
        float left = 0.f, right = duration;
        face_span_bounds(slot, *sp, left, right);
        if (right <= left) return false;
        const float minimum = (std::min)(.05f, right - left);
        newOut = std::clamp(newOut, (std::min)(left + minimum, right), right);
        newIn = std::clamp(newIn, left, (std::max)(left, newOut - minimum));
        float fi = (std::max)(0.f, fadeInSec), fo = (std::max)(0.f, fadeOutSec);
        const float maxTotal = (newOut - newIn) * .9f;
        if (fi + fo > maxTotal && fi + fo > 1e-6f) {
            const float sc = maxTotal / (fi + fo);
            fi *= sc; fo *= sc;
        }
        sp->tIn = newIn;
        sp->tStart = newIn + fi;
        sp->tEnd = newOut - fo;
        sp->tOut = newOut;
        return true;
    }

    bool reshape_face_span(int slot, int ch, uint32_t spanId, float newIn, float newOut, float fadeSec, float duration) {
        return reshape_face_span_io(slot, ch, spanId, newIn, newOut, fadeSec, fadeSec, duration);
    }

    bool move_face_span(int slot, int ch, uint32_t spanId, float deltaSec, float duration) {
        auto* sp = find_face_span_by_id(slot, ch, spanId);
        if (readOnlyUnsupported || !sp || !std::isfinite(deltaSec) || !std::isfinite(duration) || duration <= 0.f) return false;
        float left = 0.f, right = duration;
        face_span_bounds(slot, *sp, left, right);
        if (left - sp->tIn > right - sp->tOut) return false;
        const float shift = std::clamp(deltaSec, left - sp->tIn, right - sp->tOut);
        sp->tIn += shift; sp->tStart += shift; sp->tEnd += shift; sp->tOut += shift;
        return true;
    }

    bool remove_face_span(int slot, int ch, uint32_t spanId) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_face_channel(ch)) return false;
        auto& spans = actors[size_t(slot)].face[size_t(ch)].spans;
        auto it = std::find_if(spans.begin(), spans.end(), [spanId](const FaceSpan& s) { return s.id == spanId; });
        if (it == spans.end()) return false;
        spans.erase(it);
        return true;
    }

    bool set_key(int slot, int ch, float time, V3 val, Interp interp = Interp::Smooth,
                 int scope = 0, float lo = 0.f, float hi = 0.f, const KeyEase* ease = nullptr) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return false;
        const KeyEase useEase = ease ? *ease : KeyEase{};
        if (!valid_key_scope_and_ease(scope, time, lo, hi, useEase)) return false;
        if (scope == 0) lo = hi = 0.f;
        if (!sanitize_channel_value(ch, val)) return false;
        auto& keys = actors[size_t(slot)].pose[size_t(ch)].keys;
        for (auto& k : keys) {
            if (k.scope == scope && k.lo == lo && k.hi == hi && std::abs(k.time - time) <= kKeyMergeEps) {
                k.time = time;
                k.value = val;
                k.interp = interp;
                if (ease) k.ease = *ease;
                std::sort(keys.begin(), keys.end(), key_sort_less<PoseKey>);
                return true;
            }
        }
        keys.push_back({time, interp, val, scope, lo, hi, useEase});
        std::sort(keys.begin(), keys.end(), key_sort_less<PoseKey>);
        return true;
    }

    bool remove_key(int slot, int ch, float time) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].pose[size_t(ch)].keys;
        auto it = std::find_if(keys.begin(), keys.end(), [time](const PoseKey& k) {
            return std::abs(k.time - time) <= kKeyMergeEps;
        });
        if (it == keys.end()) return false;
        keys.erase(it);
        return true;
    }

    bool remove_key_at(int slot, int ch, size_t index) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].pose[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }

    bool move_key(int slot, int ch, size_t index, float newTime) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return false;
        if (!std::isfinite(newTime) || newTime < 0.f) return false;
        auto& keys = actors[size_t(slot)].pose[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        PoseKey moved = keys[index];
        if (!moved.covers(newTime)) return false;
        moved.time = newTime;
        keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(index));
        return set_key(slot, ch, moved.time, moved.value, moved.interp, moved.scope, moved.lo, moved.hi, &moved.ease);
    }

    bool set_key_interp(int slot, int ch, size_t index, Interp interp) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return false;
        auto& keys = actors[size_t(slot)].pose[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys[index].interp = interp;
        return true;
    }

    bool set_key_ease(int slot, int ch, size_t index, KeyEase ease) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch) || !ease.valid()) return false;
        auto& keys = actors[size_t(slot)].pose[size_t(ch)].keys;
        if (index >= keys.size()) return false;
        keys[index].ease = ease;
        return true;
    }

    // Insert a smooth correction span on (slot, ch). Rejects same-channel interior overlaps;
    // touching endpoints (a.tOut == b.tIn) and cross-channel overlaps are allowed.
    bool insert_span(int slot, int ch, float tCenter, float duration, V3 target,
                     float holdSec = 1.0f, float fadeSec = 0.35f, uint32_t* conflictId = nullptr) {
        if (conflictId) *conflictId = 0;
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return false;
        if (!std::isfinite(tCenter) || !std::isfinite(duration) || !std::isfinite(holdSec) || !std::isfinite(fadeSec))
            return false;
        if (duration <= 0.f || holdSec < 0.f || fadeSec < 0.f) return false;
        if (!sanitize_channel_value(ch, target)) return false;
        const float tStart = std::clamp(tCenter, 0.f, duration);
        const float tIn = (std::max)(0.f, tStart - fadeSec);
        const float tEnd = (std::min)(duration, tStart + holdSec);
        const float tOut = (std::min)(duration, tEnd + fadeSec);
        if (tOut <= tIn && duration > 0.f) return false;
        auto& spans = actors[size_t(slot)].pose[size_t(ch)].spans;
        for (const auto& s : spans) {
            if (tIn < s.tOut - 1e-5f && s.tIn < tOut - 1e-5f) {
                if (conflictId) *conflictId = s.id;
                return false;
            }
        }
        PoseSpan sp{};
        sp.id = nextSpanId++;
        sp.channel = ch;
        sp.tIn = tIn;
        sp.tStart = tStart;
        sp.tEnd = tEnd;
        sp.tOut = tOut;
        sp.target = target;
        spans.push_back(sp);
        std::sort(spans.begin(), spans.end(), [](const PoseSpan& a, const PoseSpan& b) { return a.tIn < b.tIn; });
        return true;
    }

    const PoseSpan* find_span_at(int slot, int ch, float time) const {
        if (slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return nullptr;
        for (const auto& sp : actors[slot].pose[ch].spans) {
            if (time < sp.tIn - 1e-4f) break;
            if (time <= sp.tOut + 1e-4f) return &sp;
        }
        return nullptr;
    }
    PoseSpan* find_span_at(int slot, int ch, float time) {
        return const_cast<PoseSpan*>(static_cast<const TimelineEdit&>(*this).find_span_at(slot, ch, time));
    }
    const PoseSpan* find_span_by_id(int slot, int ch, uint32_t spanId) const {
        if (slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return nullptr;
        for (const auto& sp : actors[slot].pose[ch].spans)
            if (sp.id == spanId) return &sp;
        return nullptr;
    }
    PoseSpan* find_span_by_id(int slot, int ch, uint32_t spanId) {
        return const_cast<PoseSpan*>(static_cast<const TimelineEdit&>(*this).find_span_by_id(slot, ch, spanId));
    }

    uint32_t insert_span_range(int slot, int ch, float tIn, float tStart, float tEnd, float tOut,
                               float duration, V3 target, bool clampToGap = false,
                               float anchorTime = -1.f, uint32_t* conflictId = nullptr) {
        if (conflictId) *conflictId = 0;
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch) ||
            !std::isfinite(duration) || duration <= 0.f || !std::isfinite(anchorTime) ||
            !sanitize_channel_value(ch, target)) return 0;
        for (float* time : {&tIn, &tStart, &tEnd, &tOut}) {
            if (!std::isfinite(*time)) return 0;
            *time = std::clamp(*time, 0.f, duration);
        }
        auto& spans = actors[slot].pose[ch].spans;
        const float anchor = anchorTime >= 0.f ? (std::min)(anchorTime, duration) : tStart * .5f + tEnd * .5f;
        if (clampToGap) {
            for (const auto& s : spans) {
                if (s.tOut <= anchor) tIn = (std::max)(tIn, s.tOut);
                else if (s.tIn >= anchor) {
                    tOut = (std::min)(tOut, s.tIn);
                    break;
                } else {
                    if (conflictId) *conflictId = s.id;
                    return 0;
                }
            }
            if (tOut - tIn < (std::min)(.02f, duration)) return 0;
        }
        if (tOut <= tIn || !nextSpanId) return 0;
        tStart = std::clamp(tStart, tIn, tOut);
        tEnd = std::clamp(tEnd, tStart, tOut);
        if (clampToGap && anchorTime >= 0.f) {
            if (anchor < tIn || anchor > tOut) return 0;
            tStart = (std::min)(tStart, anchor);
            tEnd = (std::max)(tEnd, anchor);
        }
        for (const auto& s : spans) {
            if (tIn < s.tOut - 1e-5f && s.tIn < tOut - 1e-5f) {
                if (conflictId) *conflictId = s.id;
                return 0;
            }
        }
        const uint32_t id = nextSpanId++;
        const auto pos = std::lower_bound(spans.begin(), spans.end(), tIn,
            [](const PoseSpan& s, float time) { return s.tIn < time; });
        spans.insert(pos, PoseSpan{id, ch, tIn, tStart, tEnd, tOut, target});
        return id;
    }

    bool update_span_target(int slot, int ch, uint32_t spanId, V3 target, float ensureHoldTime = -1.f) {
        auto* sp = find_span_by_id(slot, ch, spanId);
        if (readOnlyUnsupported || !sp || !std::isfinite(ensureHoldTime) || !sanitize_channel_value(ch, target)) return false;
        sp->target = target;
        if (ensureHoldTime >= sp->tIn && ensureHoldTime <= sp->tOut) {
            sp->tStart = (std::min)(sp->tStart, ensureHoldTime);
            sp->tEnd = (std::max)(sp->tEnd, ensureHoldTime);
        }
        return true;
    }

    // Sorted tracks keep the same order while a clip stays between its neighbours.
    void span_bounds(int slot, const PoseSpan& sp, float& left, float& right) const {
        if (slot < 0 || slot >= kMaxActors || !is_valid_channel(sp.channel)) return;
        const auto& spans = actors[slot].pose[sp.channel].spans;
        const auto it = std::find_if(spans.begin(), spans.end(), [&](const PoseSpan& s) { return s.id == sp.id; });
        if (it == spans.end()) return;
        if (it != spans.begin()) left = (std::max)(left, (it - 1)->tOut);
        if (it + 1 != spans.end()) right = (std::min)(right, (it + 1)->tIn);
    }

    bool reshape_span_io(int slot, int ch, uint32_t spanId, float newIn, float newOut,
                         float fadeInSec, float fadeOutSec, float duration) {
        auto* sp = find_span_by_id(slot, ch, spanId);
        if (readOnlyUnsupported || !sp || !std::isfinite(newIn) || !std::isfinite(newOut) ||
            !std::isfinite(fadeInSec) || !std::isfinite(fadeOutSec) || !std::isfinite(duration) || duration <= 0.f) return false;
        float left = 0.f, right = duration;
        span_bounds(slot, *sp, left, right);
        if (right <= left) return false;
        const float minimum = (std::min)(.05f, right - left);
        newOut = std::clamp(newOut, (std::min)(left + minimum, right), right);
        newIn = std::clamp(newIn, left, (std::max)(left, newOut - minimum));
        float fi = (std::max)(0.f, fadeInSec), fo = (std::max)(0.f, fadeOutSec);
        const float maxTotal = (newOut - newIn) * .9f;
        if (fi + fo > maxTotal && fi + fo > 1e-6f) {
            const float sc = maxTotal / (fi + fo);
            fi *= sc; fo *= sc;
        }
        sp->tIn = newIn;
        sp->tStart = newIn + fi;
        sp->tEnd = newOut - fo;
        sp->tOut = newOut;
        return true;
    }

    bool reshape_span(int slot, int ch, uint32_t spanId, float newIn, float newOut, float fadeSec, float duration) {
        return reshape_span_io(slot, ch, spanId, newIn, newOut, fadeSec, fadeSec, duration);
    }

    bool move_span(int slot, int ch, uint32_t spanId, float deltaSec, float duration) {
        auto* sp = find_span_by_id(slot, ch, spanId);
        if (readOnlyUnsupported || !sp || !std::isfinite(deltaSec) || !std::isfinite(duration) || duration <= 0.f) return false;
        float left = 0.f, right = duration;
        span_bounds(slot, *sp, left, right);
        if (left - sp->tIn > right - sp->tOut) return false;
        const float shift = std::clamp(deltaSec, left - sp->tIn, right - sp->tOut);
        sp->tIn += shift;
        sp->tStart += shift;
        sp->tEnd += shift;
        sp->tOut += shift;
        return true;
    }

    bool remove_span(int slot, int ch, uint32_t spanId) {
        if (readOnlyUnsupported || slot < 0 || slot >= kMaxActors || !is_valid_channel(ch)) return false;
        auto& spans = actors[size_t(slot)].pose[size_t(ch)].spans;
        auto it = std::find_if(spans.begin(), spans.end(), [spanId](const PoseSpan& s) { return s.id == spanId; });
        if (it == spans.end()) return false;
        spans.erase(it);
        return true;
    }

    static bool contacts_overlap_time(float aStart, float aEnd, float bStart, float bEnd) noexcept {
        return aStart < bEnd - 1e-5f && bStart < aEnd - 1e-5f;
    }

    static int contact_dep_node(const ContactLock& c) noexcept {
        if (c.targetType != ContactTargetType::ActorAnchor) return -1;
        if (c.targetAnchor == ContactAnchor::LeftPalm) return c.targetActor * 4 + int(ContactLimb::LeftHand);
        if (c.targetAnchor == ContactAnchor::RightPalm) return c.targetActor * 4 + int(ContactLimb::RightHand);
        return -1;
    }

    ContactReject validate_contact_candidate(const ContactLock& cand, uint32_t ignoreId = 0,
                                             uint32_t* conflictId = nullptr) const {
        if (conflictId) *conflictId = 0;
        if (readOnlyUnsupported) return ContactReject::ReadOnly;
        ContactLock copy = cand;
        if (!sanitize_contact(copy)) return ContactReject::InvalidArgs;
        if (copy.targetType == ContactTargetType::ActorAnchor && copy.targetActor == copy.sourceActor)
            return ContactReject::SelfContact;
        if (!copy.enabled) return ContactReject::Ok;

        // 1) Same-source limb overlap check (left-closed, right-open [start, end)).
        for (const auto& existing : contacts) {
            if (existing.id == ignoreId || !existing.enabled) continue;
            if (existing.sourceActor == copy.sourceActor && existing.sourceLimb == copy.sourceLimb &&
                contacts_overlap_time(copy.start, copy.end, existing.start, existing.end)) {
                if (conflictId) *conflictId = existing.id;
                return ContactReject::SameSourceOverlap;
            }
        }

        // 2) Simultaneous limb-graph cycle check across all critical time slices within [copy.start, copy.end).
        std::vector<float> cuts;
        cuts.reserve(contacts.size() * 2 + 2);
        cuts.push_back(copy.start);
        cuts.push_back(copy.end);
        for (const auto& existing : contacts) {
            if (existing.id == ignoreId || !existing.enabled) continue;
            if (!contacts_overlap_time(copy.start, copy.end, existing.start, existing.end)) continue;
            if (existing.start > copy.start && existing.start < copy.end) cuts.push_back(existing.start);
            if (existing.end > copy.start && existing.end < copy.end) cuts.push_back(existing.end);
        }
        std::sort(cuts.begin(), cuts.end());
        for (size_t ci = 0; ci + 1 < cuts.size(); ++ci) {
            if (cuts[ci + 1] - cuts[ci] <= 1e-5f) continue;
            const float mid = 0.5f * (cuts[ci] + cuts[ci + 1]);
            // Directed edges: sourceNode -> targetNode (at most 1 outgoing edge per limb node!).
            int nextNode[kMaxActors * 4];
            uint32_t edgeId[kMaxActors * 4]{};
            for (int& n : nextNode) n = -1;
            const int candSrc = copy.sourceActor * 4 + int(copy.sourceLimb);
            nextNode[candSrc] = contact_dep_node(copy);
            edgeId[candSrc] = copy.id;
            for (const auto& existing : contacts) {
                if (existing.id == ignoreId || !existing.enabled) continue;
                if (mid < existing.start || mid >= existing.end) continue;
                const int sn = existing.sourceActor * 4 + int(existing.sourceLimb);
                nextNode[sn] = contact_dep_node(existing);
                edgeId[sn] = existing.id;
            }
            // Walk from candSrc; if we ever return to candSrc or hit a cycle, reject and point at the conflicting edge.
            int cur = nextNode[candSrc];
            bool visited[kMaxActors * 4]{};
            visited[candSrc] = true;
            uint32_t lastOtherId = 0;
            while (cur >= 0) {
                if (edgeId[cur] != 0 && edgeId[cur] != copy.id) lastOtherId = edgeId[cur];
                if (visited[cur]) {
                    if (conflictId) *conflictId = lastOtherId;
                    return ContactReject::CycleDependency;
                }
                visited[cur] = true;
                cur = nextNode[cur];
            }
        }
        return ContactReject::Ok;
    }

    const ContactLock* find_contact(uint32_t contactId) const noexcept {
        for (const auto& c : contacts) if (c.id == contactId) return &c;
        return nullptr;
    }
    ContactLock* find_contact(uint32_t contactId) noexcept {
        for (auto& c : contacts) if (c.id == contactId) return &c;
        return nullptr;
    }
    const ContactLock* find_contact_at(int sourceActor, ContactLimb limb, float time, bool enabledOnly = true) const noexcept {
        for (const auto& c : contacts) {
            if (enabledOnly && !c.enabled) continue;
            if (c.sourceActor == sourceActor && c.sourceLimb == limb && time >= c.start && time < c.end)
                return &c;
        }
        return nullptr;
    }

    uint32_t add_contact(ContactLock c, ContactReject* outReject = nullptr, uint32_t* conflictId = nullptr) {
        if (conflictId) *conflictId = 0;
        if (contacts.size() >= kMaxContacts || !nextContactId) {
            if (outReject) *outReject = ContactReject::LimitReached;
            return 0;
        }
        if (!sanitize_contact(c)) {
            if (outReject) *outReject = ContactReject::InvalidArgs;
            return 0;
        }
        const ContactReject rej = validate_contact_candidate(c, 0, conflictId);
        if (outReject) *outReject = rej;
        if (rej != ContactReject::Ok) return 0;
        c.id = nextContactId++;
        contacts.push_back(c);
        std::sort(contacts.begin(), contacts.end(), [](const ContactLock& a, const ContactLock& b) {
            if (a.sourceActor != b.sourceActor) return a.sourceActor < b.sourceActor;
            if (a.sourceLimb != b.sourceLimb) return a.sourceLimb < b.sourceLimb;
            if (a.start != b.start) return a.start < b.start;
            return a.id < b.id;
        });
        return c.id;
    }

    ContactReject update_contact(const ContactLock& updated, uint32_t* conflictId = nullptr) {
        auto* existing = find_contact(updated.id);
        if (!existing) return ContactReject::InvalidArgs;
        ContactLock copy = updated;
        if (!sanitize_contact(copy)) return ContactReject::InvalidArgs;
        const ContactReject rej = validate_contact_candidate(copy, copy.id, conflictId);
        if (rej != ContactReject::Ok) return rej;
        *existing = copy;
        std::sort(contacts.begin(), contacts.end(), [](const ContactLock& a, const ContactLock& b) {
            if (a.sourceActor != b.sourceActor) return a.sourceActor < b.sourceActor;
            if (a.sourceLimb != b.sourceLimb) return a.sourceLimb < b.sourceLimb;
            if (a.start != b.start) return a.start < b.start;
            return a.id < b.id;
        });
        return ContactReject::Ok;
    }

    ContactReject reshape_contact(uint32_t contactId, float newStart, float newEnd,
                                  float fadeIn, float fadeOut, float duration, uint32_t* conflictId = nullptr) {
        const auto* existing = find_contact(contactId);
        if (!existing || !std::isfinite(newStart) || !std::isfinite(newEnd) ||
            !std::isfinite(fadeIn) || !std::isfinite(fadeOut) || !std::isfinite(duration) || duration <= 0.f)
            return ContactReject::InvalidArgs;
        ContactLock copy = *existing;
        const float minLen = (std::min)(0.05f, duration);
        newEnd = std::clamp(newEnd, minLen, duration);
        newStart = std::clamp(newStart, 0.f, (std::max)(0.f, newEnd - minLen));
        if (!copy.keys.empty()) {
            newStart = (std::min)(newStart, copy.keys.front().time);
            newEnd = (std::max)(newEnd, copy.keys.back().time);
        }
        copy.start = newStart;
        copy.end = newEnd;
        copy.fadeIn = (std::max)(0.f, fadeIn);
        copy.fadeOut = (std::max)(0.f, fadeOut);
        return update_contact(copy, conflictId);
    }

    ContactReject move_contact(uint32_t contactId, float deltaSec, float duration, uint32_t* conflictId = nullptr) {
        const auto* existing = find_contact(contactId);
        if (!existing || !std::isfinite(deltaSec) || !std::isfinite(duration) || duration <= 0.f)
            return ContactReject::InvalidArgs;
        const float shift = std::clamp(deltaSec, -existing->start, duration - existing->end);
        ContactLock copy = *existing;
        copy.start += shift;
        copy.end += shift;
        for (auto& k : copy.keys) k.time += shift;
        return update_contact(copy, conflictId);
    }

    ContactReject set_contact_enabled(uint32_t contactId, bool enabled, uint32_t* conflictId = nullptr) {
        const auto* existing = find_contact(contactId);
        if (!existing) return ContactReject::InvalidArgs;
        ContactLock copy = *existing;
        copy.enabled = enabled;
        return update_contact(copy, conflictId);
    }

    ContactReject set_contact_offsets(uint32_t contactId, V3 sourceLocalOffset, V3 targetOffset) {
        const auto* existing = find_contact(contactId);
        if (!existing) return ContactReject::InvalidArgs;
        ContactLock copy = *existing;
        copy.sourceLocalOffset = sourceLocalOffset;
        copy.targetOffset = targetOffset;
        return update_contact(copy, nullptr);
    }

    ContactReject set_contact_strength(uint32_t contactId, float strength) {
        const auto* existing = find_contact(contactId);
        if (!existing) return ContactReject::InvalidArgs;
        ContactLock copy = *existing;
        copy.strength = strength;
        return update_contact(copy, nullptr);
    }

    bool set_contact_key(uint32_t contactId, ContactKey key, bool preserveEase = true) {
        if (readOnlyUnsupported || !std::isfinite(key.time) || !std::isfinite(key.strength) ||
            !wuwa_live_pose::finite(key.sourceLocalOffset) || !wuwa_live_pose::finite(key.targetOffset) ||
            !key.ease.valid()) return false;
        auto* existing = find_contact(contactId);
        if (!existing || key.time < existing->start - 1e-4f || key.time > existing->end + 1e-4f) return false;
        key.time = std::clamp(key.time, existing->start, existing->end);
        ContactLock copy = *existing;
        bool merged = false;
        for (auto& k : copy.keys) {
            if (std::abs(k.time - key.time) <= kKeyMergeEps) {
                const KeyEase prevEase = k.ease;
                k = key;
                if (preserveEase && !key.ease.enabled) k.ease = prevEase;
                merged = true;
                break;
            }
        }
        if (!merged) copy.keys.push_back(key);
        return update_contact(copy, nullptr) == ContactReject::Ok;
    }

    bool remove_contact_key_at(uint32_t contactId, size_t index) {
        if (readOnlyUnsupported) return false;
        auto* existing = find_contact(contactId);
        if (!existing || index >= existing->keys.size()) return false;
        existing->keys.erase(existing->keys.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }

    bool move_contact_key(uint32_t contactId, size_t index, float newTime) {
        if (readOnlyUnsupported || !std::isfinite(newTime)) return false;
        auto* existing = find_contact(contactId);
        if (!existing || index >= existing->keys.size()) return false;
        if (newTime < existing->start - 1e-4f || newTime > existing->end + 1e-4f) return false;
        ContactLock copy = *existing;
        ContactKey moved = copy.keys[index];
        moved.time = std::clamp(newTime, copy.start, copy.end);
        copy.keys.erase(copy.keys.begin() + static_cast<std::ptrdiff_t>(index));
        bool merged = false;
        for (auto& k : copy.keys) {
            if (std::abs(k.time - moved.time) <= kKeyMergeEps) {
                k = moved;
                merged = true;
                break;
            }
        }
        if (!merged) copy.keys.push_back(moved);
        return update_contact(copy, nullptr) == ContactReject::Ok;
    }

    bool set_contact_key_interp(uint32_t contactId, size_t index, Interp interp) {
        if (readOnlyUnsupported) return false;
        auto* existing = find_contact(contactId);
        if (!existing || index >= existing->keys.size()) return false;
        existing->keys[index].interp = interp;
        return true;
    }

    bool set_contact_key_ease(uint32_t contactId, size_t index, KeyEase ease) {
        if (readOnlyUnsupported || !ease.valid()) return false;
        auto* existing = find_contact(contactId);
        if (!existing || index >= existing->keys.size()) return false;
        existing->keys[index].ease = ease;
        return true;
    }

    ContactReject swap_contact_direction(uint32_t contactId, uint32_t* conflictId = nullptr) {
        const auto* existing = find_contact(contactId);
        if (!existing) return ContactReject::InvalidArgs;
        if (existing->targetType != ContactTargetType::ActorAnchor ||
            !is_hand_limb(existing->sourceLimb) || !is_palm_anchor(existing->targetAnchor))
            return ContactReject::NotSwappable;
        ContactLock swapped = *existing;
        swapped.sourceActor = existing->targetActor;
        swapped.sourceLimb = existing->targetAnchor == ContactAnchor::LeftPalm ? ContactLimb::LeftHand : ContactLimb::RightHand;
        swapped.sourceLocalOffset = existing->targetOffset;
        swapped.targetActor = existing->sourceActor;
        swapped.targetAnchor = existing->sourceLimb == ContactLimb::LeftHand ? ContactAnchor::LeftPalm : ContactAnchor::RightPalm;
        swapped.targetOffset = existing->sourceLocalOffset;
        for (auto& k : swapped.keys) std::swap(k.sourceLocalOffset, k.targetOffset);
        return update_contact(swapped, conflictId);
    }

    bool remove_contact(uint32_t contactId) {
        if (readOnlyUnsupported) return false;
        auto it = std::find_if(contacts.begin(), contacts.end(), [contactId](const ContactLock& c) { return c.id == contactId; });
        if (it == contacts.end()) return false;
        contacts.erase(it);
        return true;
    }
};

struct TimelineHistory {
    std::vector<TimelineEdit> undoStack;
    std::vector<TimelineEdit> redoStack;
    uint64_t activeDragToken{0};

    void clear() {
        undoStack.clear();
        redoStack.clear();
        activeDragToken = 0;
    }
    void push_before(const TimelineEdit& before, uint64_t dragToken = 0) {
        if (dragToken != 0 && dragToken == activeDragToken) return;
        activeDragToken = dragToken;
        if (undoStack.size() >= kMaxUndoSteps) undoStack.erase(undoStack.begin());
        undoStack.push_back(before);
        redoStack.clear();
    }
    void end_drag() noexcept { activeDragToken = 0; }
    bool can_undo() const noexcept { return !undoStack.empty(); }
    bool can_redo() const noexcept { return !redoStack.empty(); }
    bool undo(TimelineEdit& current) {
        if (undoStack.empty()) return false;
        activeDragToken = 0;
        if (redoStack.size() >= kMaxUndoSteps) redoStack.erase(redoStack.begin());
        redoStack.push_back(current);
        current = std::move(undoStack.back());
        undoStack.pop_back();
        return true;
    }
    bool redo(TimelineEdit& current) {
        if (redoStack.empty()) return false;
        activeDragToken = 0;
        if (undoStack.size() >= kMaxUndoSteps) undoStack.erase(undoStack.begin());
        undoStack.push_back(current);
        current = std::move(redoStack.back());
        redoStack.pop_back();
        return true;
    }
};

inline std::string serialize_wle(const TimelineEdit& edit, uint64_t genOverride = 0) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(9);
    const uint64_t gen = genOverride ? genOverride : edit.saveGen;
    out << "WLE1\n";
    out << "META 1 " << gen << '\n';
    out << "CAM_META " << (edit.cameraEnabled ? 1 : 0) << '\n';
    for (int s = 0; s < kMaxActors; ++s) {
        const auto& a = edit.actors[size_t(s)];
        if (a.authoredModel < 0 && a.empty()) continue;
        out << "ACTOR " << s << ' ' << a.authoredModel << ' '
            << (a.poseEnabled ? 1 : 0) << ' ' << (a.faceEnabled ? 1 : 0) << ' '
            << (a.magnetEnabled[0] ? 1 : 0) << ' ' << (a.magnetEnabled[1] ? 1 : 0) << '\n';
        for (int ch = 0; ch < kNumPoseChannels; ++ch) {
            const auto& tr = a.pose[size_t(ch)];
            const std::string tok = channel_token(ch);
            for (const auto& k : tr.keys) {
                out << "POSE " << s << " KEY " << tok << ' ' << k.time << ' ' << interp_token(k.interp)
                    << ' ' << k.value.x << ' ' << k.value.y << ' ' << k.value.z;
                if (k.scope || k.ease.enabled) {
                    out << " CURVE1 " << k.scope << ' ' << k.lo << ' ' << k.hi << ' '
                        << int(k.ease.enabled) << ' ' << k.ease.x1 << ' ' << k.ease.y1 << ' ' << k.ease.x2 << ' ' << k.ease.y2;
                }
                out << '\n';
            }
            for (const auto& sp : tr.spans) {
                out << "POSE " << s << " SPAN " << sp.id << ' ' << tok << ' '
                    << sp.tIn << ' ' << sp.tStart << ' ' << sp.tEnd << ' ' << sp.tOut << ' '
                    << sp.target.x << ' ' << sp.target.y << ' ' << sp.target.z << '\n';
            }
        }
        for (int ch = 0; ch < kFaceChannels; ++ch) {
            const auto& tr = a.face[size_t(ch)];
            for (const auto& k : tr.keys) {
                out << "FACE " << s << " KEY " << ch << ' ' << k.time << ' ' << interp_token(k.interp)
                    << ' ' << face_mode_token(k.mode) << ' ' << k.value << ' ' << k.overrideAlpha;
                if (k.scope || k.ease.enabled) {
                    out << " CURVE1 " << k.scope << ' ' << k.lo << ' ' << k.hi << ' '
                        << int(k.ease.enabled) << ' ' << k.ease.x1 << ' ' << k.ease.y1 << ' ' << k.ease.x2 << ' ' << k.ease.y2;
                }
                out << '\n';
            }
            for (const auto& sp : tr.spans) {
                out << "FACE " << s << " SPAN " << sp.id << ' ' << ch << ' ' << face_mode_token(sp.mode) << ' '
                    << sp.tIn << ' ' << sp.tStart << ' ' << sp.tEnd << ' ' << sp.tOut << ' '
                    << sp.target << ' ' << sp.overrideAlpha << '\n';
            }
        }
        for (int ch = 0; ch < kTongueChannels; ++ch) {
            const auto& tr = a.tongue[size_t(ch)];
            for (const auto& k : tr.keys) {
                out << "TONGUE " << s << " KEY " << ch << ' ' << k.time << ' ' << interp_token(k.interp)
                    << ' ' << k.value;
                if (k.scope || k.ease.enabled) {
                    out << " CURVE1 " << k.scope << ' ' << k.lo << ' ' << k.hi << ' '
                        << int(k.ease.enabled) << ' ' << k.ease.x1 << ' ' << k.ease.y1 << ' ' << k.ease.x2 << ' ' << k.ease.y2;
                }
                out << '\n';
            }
            for (const auto& sp : tr.spans) {
                out << "TONGUE " << s << " SPAN " << sp.id << ' ' << ch << ' '
                    << sp.tIn << ' ' << sp.tStart << ' ' << sp.tEnd << ' ' << sp.tOut << ' '
                    << sp.target << '\n';
            }
        }
    }
    for (const auto& c : edit.contacts) {
        out << "CONTACT " << c.id << ' ' << (c.enabled ? 1 : 0) << ' '
            << c.sourceActor << ' ' << contact_limb_token(c.sourceLimb) << ' '
            << c.sourceLocalOffset.x << ' ' << c.sourceLocalOffset.y << ' ' << c.sourceLocalOffset.z << ' '
            << contact_target_type_token(c.targetType) << ' '
            << (c.targetType == ContactTargetType::ActorAnchor ? c.targetActor : -1) << ' '
            << (c.targetType == ContactTargetType::ActorAnchor ? contact_anchor_token(c.targetAnchor) : "NONE") << ' '
            << c.targetOffset.x << ' ' << c.targetOffset.y << ' ' << c.targetOffset.z << ' '
            << c.start << ' ' << c.end << ' ' << c.fadeIn << ' ' << c.fadeOut << ' ' << c.strength << '\n';
        for (const auto& ck : c.keys) {
            out << "CONTACT_KEY " << c.id << ' ' << ck.time << ' ' << interp_token(ck.interp) << ' '
                << ck.strength << ' '
                << ck.sourceLocalOffset.x << ' ' << ck.sourceLocalOffset.y << ' ' << ck.sourceLocalOffset.z << ' '
                << ck.targetOffset.x << ' ' << ck.targetOffset.y << ' ' << ck.targetOffset.z;
            if (ck.ease.enabled) {
                out << " EASE1 1 " << ck.ease.x1 << ' ' << ck.ease.y1 << ' ' << ck.ease.x2 << ' ' << ck.ease.y2;
            }
            out << '\n';
        }
    }
    for (const auto& ck : edit.cameraKeys) {
        out << "CAM " << ck.time << ' ' << interp_token(ck.interp) << ' ' << camera_mode_token(ck.mode) << ' '
            << ck.pos.x << ' ' << ck.pos.y << ' ' << ck.pos.z << ' '
            << ck.distance << ' ' << ck.pitch << ' ' << ck.yaw << ' ' << ck.roll << ' '
            << ck.fov << ' ' << ck.blendWeight;
        if(ck.scope||std::any_of(ck.ease.begin(),ck.ease.end(),[](const auto& c){return c.enabled;})){
            out<<" CURVE1 "<<ck.scope<<' '<<ck.lo<<' '<<ck.hi;
            for(auto& c:ck.ease)out<<' '<<int(c.enabled)<<' '<<c.x1<<' '<<c.y1<<' '<<c.x2<<' '<<c.y2;
        }
        out<<'\n';
    }
    for (const auto& cs : edit.cameraSpans) {
        out << "CAM_SPAN " << cs.id << ' ' << camera_mode_token(cs.mode) << ' ' << (cs.hardCut ? 1 : 0) << ' '
            << cs.tIn << ' ' << cs.tStart << ' ' << cs.tEnd << ' ' << cs.tOut << ' '
            << cs.pos.x << ' ' << cs.pos.y << ' ' << cs.pos.z << ' '
            << cs.distance << ' ' << cs.pitch << ' ' << cs.yaw << ' ' << cs.roll << ' '
            << cs.fov << ' ' << cs.blendWeight << '\n';
    }
    return out.str();
}

enum class WleStatus : uint8_t {
    Ok = 0,
    MissingFile,
    RecoveredFromBackup,
    ReadOnlyUnsupported,
    Oversized,
    Corrupt,
    IoError
};

inline WleStatus parse_wle(std::string_view text, TimelineEdit& out) {
    out = TimelineEdit{};
    if (text.size() > kMaxWleBytes) return WleStatus::Oversized;
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    std::string line;
    bool gotHeader = false;
    uint32_t maxSpanId = 0;
    uint32_t maxContactId = 0;
    uint32_t maxFaceSpanId = 0;
    uint32_t maxTongueSpanId = 0;
    uint32_t maxCameraSpanId = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        ls.imbue(std::locale::classic());
        std::string rec;
        if (!(ls >> rec)) continue;
        if (!gotHeader) {
            gotHeader = true;
            if (rec == "WLE1") continue;
            if (rec.rfind("WLE", 0) == 0 && rec.size() > 3) {
                uint32_t ver = 0;
                for (size_t i = 3; i < rec.size(); ++i) {
                    if (rec[i] < '0' || rec[i] > '9') return WleStatus::Corrupt;
                    ver = ver * 10u + uint32_t(rec[i] - '0');
                }
                if (ver > 1) {
                    out.formatVersion = ver;
                    out.readOnlyUnsupported = true;
                    out.unsupportedReason = "newer_format_" + rec;
                    continue;
                }
            }
            return WleStatus::Corrupt;
        }
        if (rec == "META") {
            uint32_t ver = 0; uint64_t gen = 0;
            if (!(ls >> ver >> gen) || ver == 0) return WleStatus::Corrupt;
            out.formatVersion = ver;
            out.saveGen = gen;
            if (ver > 1) {
                out.readOnlyUnsupported = true;
                out.unsupportedReason = "newer_meta_v" + std::to_string(ver);
            }
        } else if (rec == "CAM_META") {
            int ce = 1;
            if (!(ls >> ce) || (ce != 0 && ce != 1)) return WleStatus::Corrupt;
            out.cameraEnabled = ce != 0;
        } else if (rec == "ACTOR") {
            int s = -1, model = -1, pe = 1, fe = 1, ml = 1, mr = 1;
            if (!(ls >> s >> model >> pe >> fe >> ml >> mr) || s < 0 || s >= kMaxActors)
                return WleStatus::Corrupt;
            if ((pe != 0 && pe != 1) || (fe != 0 && fe != 1) ||
                (ml != 0 && ml != 1) || (mr != 0 && mr != 1))
                return WleStatus::Corrupt;
            auto& a = out.actors[size_t(s)];
            a.authoredModel = model;
            a.poseEnabled = pe != 0;
            a.faceEnabled = fe != 0;
            a.magnetEnabled[0] = ml != 0;
            a.magnetEnabled[1] = mr != 0;
        } else if (rec == "POSE") {
            int s = -1;
            std::string kind;
            if (!(ls >> s >> kind) || s < 0 || s >= kMaxActors) return WleStatus::Corrupt;
            if (kind == "KEY") {
                std::string chTok, interpTok;
                float t = 0.f; V3 v{};
                if (!(ls >> chTok >> t >> interpTok >> v.x >> v.y >> v.z)) return WleStatus::Corrupt;
                const int ch = parse_channel_token(chTok);
                Interp interp{};
                if (!is_valid_channel(ch) || !parse_interp_token(interpTok, interp)) return WleStatus::Corrupt;
                if (!std::isfinite(t) || t < 0.f || !wuwa_live_pose::finite(v)) return WleStatus::Corrupt;
                if (is_root_pos_channel(ch) && std::abs(v.x) > kMaxRootPosCm + 1e-3f) return WleStatus::Corrupt;
                int scope = 0; float lo = 0.f, hi = 0.f; KeyEase ease{};
                std::string ext;
                if (ls >> ext) {
                    int en = 0;
                    if (ext != "CURVE1" || !(ls >> scope >> lo >> hi >> en >> ease.x1 >> ease.y1 >> ease.x2 >> ease.y2) ||
                        (en != 0 && en != 1)) return WleStatus::Corrupt;
                    ease.enabled = en != 0;
                    if (!valid_key_scope_and_ease(scope, t, lo, hi, ease)) return WleStatus::Corrupt;
                    if (scope == 0) lo = hi = 0.f;
                }
                sanitize_channel_value(ch, v);
                auto& keys = out.actors[size_t(s)].pose[size_t(ch)].keys;
                bool merged = false;
                for (auto& k : keys) {
                    if (k.scope == scope && k.lo == lo && k.hi == hi && std::abs(k.time - t) <= kKeyMergeEps) {
                        k.time = t; k.interp = interp; k.value = v; k.ease = ease;
                        merged = true; break;
                    }
                }
                if (!merged) keys.push_back({t, interp, v, scope, lo, hi, ease});
            } else if (kind == "SPAN") {
                uint32_t id = 0; std::string chTok;
                float tIn = 0.f, tStart = 0.f, tEnd = 0.f, tOut = 0.f;
                V3 v{};
                if (!(ls >> id >> chTok >> tIn >> tStart >> tEnd >> tOut >> v.x >> v.y >> v.z))
                    return WleStatus::Corrupt;
                const int ch = parse_channel_token(chTok);
                if (!is_valid_channel(ch) || id == 0) return WleStatus::Corrupt;
                if (!std::isfinite(tIn) || !std::isfinite(tStart) || !std::isfinite(tEnd) || !std::isfinite(tOut) ||
                    !wuwa_live_pose::finite(v)) return WleStatus::Corrupt;
                if (tIn < 0.f || tIn > tStart + 1e-5f || tStart > tEnd + 1e-5f || tEnd > tOut + 1e-5f)
                    return WleStatus::Corrupt;
                if (is_root_pos_channel(ch) && std::abs(v.x) > kMaxRootPosCm + 1e-3f) return WleStatus::Corrupt;
                sanitize_channel_value(ch, v);
                auto& spans = out.actors[size_t(s)].pose[size_t(ch)].spans;
                for (const auto& existing : spans) {
                    if (tIn < existing.tOut - 1e-5f && existing.tIn < tOut - 1e-5f) return WleStatus::Corrupt;
                }
                spans.push_back({id, ch, tIn, tStart, tEnd, tOut, v});
                if (id > maxSpanId) maxSpanId = id;
            } else {
                out.readOnlyUnsupported = true;
                if (out.unsupportedReason.empty()) out.unsupportedReason = "unsupported_pose_" + kind;
            }
        } else if (rec == "CONTACT") {
            ContactLock c{};
            int en = 1;
            std::string limbTok, typeTok, anchorTok;
            if (!(ls >> c.id >> en >> c.sourceActor >> limbTok
                     >> c.sourceLocalOffset.x >> c.sourceLocalOffset.y >> c.sourceLocalOffset.z
                     >> typeTok >> c.targetActor >> anchorTok
                     >> c.targetOffset.x >> c.targetOffset.y >> c.targetOffset.z
                     >> c.start >> c.end >> c.fadeIn >> c.fadeOut >> c.strength))
                return WleStatus::Corrupt;
            if (c.id == 0 || (en != 0 && en != 1)) return WleStatus::Corrupt;
            if (!parse_contact_limb_token(limbTok, c.sourceLimb) ||
                !parse_contact_target_type_token(typeTok, c.targetType) ||
                !parse_contact_anchor_token(anchorTok, c.targetAnchor))
                return WleStatus::Corrupt;
            c.enabled = en != 0;
            if (out.contacts.size() >= kMaxContacts || !sanitize_contact(c)) return WleStatus::Corrupt;
            if (out.find_contact(c.id)) return WleStatus::Corrupt;
            const bool savedRO = out.readOnlyUnsupported;
            out.readOnlyUnsupported = false;
            const ContactReject rej = out.validate_contact_candidate(c, 0, nullptr);
            out.readOnlyUnsupported = savedRO;
            if (rej != ContactReject::Ok) return WleStatus::Corrupt;
            out.contacts.push_back(c);
            if (c.id > maxContactId) maxContactId = c.id;
        } else if (rec == "CONTACT_KEY") {
            uint32_t cid = 0;
            ContactKey ck{};
            std::string interpTok;
            if (!(ls >> cid >> ck.time >> interpTok >> ck.strength
                     >> ck.sourceLocalOffset.x >> ck.sourceLocalOffset.y >> ck.sourceLocalOffset.z
                     >> ck.targetOffset.x >> ck.targetOffset.y >> ck.targetOffset.z))
                return WleStatus::Corrupt;
            if (cid == 0 || !parse_interp_token(interpTok, ck.interp)) return WleStatus::Corrupt;
            std::string ext;
            if (ls >> ext) {
                int en = 0;
                if (ext != "EASE1" || !(ls >> en >> ck.ease.x1 >> ck.ease.y1 >> ck.ease.x2 >> ck.ease.y2) ||
                    (en != 0 && en != 1) || !ck.ease.valid()) return WleStatus::Corrupt;
                ck.ease.enabled = en != 0;
            }
            auto* parent = out.find_contact(cid);
            if (!parent) return WleStatus::Corrupt;
            if (!std::isfinite(ck.time) || !std::isfinite(ck.strength) ||
                !wuwa_live_pose::finite(ck.sourceLocalOffset) || !wuwa_live_pose::finite(ck.targetOffset) ||
                ck.time < parent->start - 1e-4f || ck.time > parent->end + 1e-4f)
                return WleStatus::Corrupt;
            ck.time = std::clamp(ck.time, parent->start, parent->end);
            bool merged = false;
            for (auto& k : parent->keys) {
                if (std::abs(k.time - ck.time) <= kKeyMergeEps) {
                    k = ck;
                    merged = true;
                    break;
                }
            }
            if (!merged) parent->keys.push_back(ck);
        } else if (rec == "FACE") {
            int s = -1;
            std::string kind;
            if (!(ls >> s >> kind) || s < 0 || s >= kMaxActors) return WleStatus::Corrupt;
            if (kind == "KEY") {
                int ch = -1; float t = 0.f, v = 0.f, alpha = 1.f;
                std::string interpTok, modeTok;
                if (!(ls >> ch >> t >> interpTok >> modeTok >> v >> alpha)) return WleStatus::Corrupt;
                Interp interp{}; FaceMode mode{};
                if (!is_valid_face_channel(ch) || !parse_interp_token(interpTok, interp) ||
                    !parse_face_mode_token(modeTok, mode)) return WleStatus::Corrupt;
                if (!std::isfinite(t) || t < 0.f || !std::isfinite(v) || !std::isfinite(alpha) ||
                    v < -1e-4f || v > 1.0001f || alpha < -1e-4f || alpha > 1.0001f)
                    return WleStatus::Corrupt;
                v = std::clamp(v, 0.f, 1.f);
                alpha = std::clamp(alpha, 0.f, 1.f);
                int scope = 0; float lo = 0.f, hi = 0.f; KeyEase ease{};
                std::string ext;
                if (ls >> ext) {
                    int en = 0;
                    if (ext != "CURVE1" || !(ls >> scope >> lo >> hi >> en >> ease.x1 >> ease.y1 >> ease.x2 >> ease.y2) ||
                        (en != 0 && en != 1)) return WleStatus::Corrupt;
                    ease.enabled = en != 0;
                    if (!valid_key_scope_and_ease(scope, t, lo, hi, ease)) return WleStatus::Corrupt;
                    if (scope == 0) lo = hi = 0.f;
                }
                auto& keys = out.actors[size_t(s)].face[size_t(ch)].keys;
                bool merged = false;
                for (auto& k : keys) {
                    if (k.scope == scope && k.lo == lo && k.hi == hi && std::abs(k.time - t) <= kKeyMergeEps) {
                        k.time = t; k.interp = interp; k.mode = mode; k.value = v; k.overrideAlpha = alpha; k.ease = ease;
                        merged = true; break;
                    }
                }
                if (!merged) keys.push_back({t, interp, mode, v, alpha, scope, lo, hi, ease});
            } else if (kind == "SPAN") {
                uint32_t id = 0; int ch = -1; std::string modeTok;
                float tIn = 0.f, tStart = 0.f, tEnd = 0.f, tOut = 0.f, v = 0.f, alpha = 1.f;
                if (!(ls >> id >> ch >> modeTok >> tIn >> tStart >> tEnd >> tOut >> v >> alpha))
                    return WleStatus::Corrupt;
                FaceMode mode{};
                if (!is_valid_face_channel(ch) || id == 0 || !parse_face_mode_token(modeTok, mode))
                    return WleStatus::Corrupt;
                if (!std::isfinite(tIn) || !std::isfinite(tStart) || !std::isfinite(tEnd) || !std::isfinite(tOut) ||
                    !std::isfinite(v) || !std::isfinite(alpha)) return WleStatus::Corrupt;
                if (tIn < 0.f || tIn > tStart + 1e-5f || tStart > tEnd + 1e-5f || tEnd > tOut + 1e-5f ||
                    v < -1e-4f || v > 1.0001f || alpha < -1e-4f || alpha > 1.0001f)
                    return WleStatus::Corrupt;
                v = std::clamp(v, 0.f, 1.f);
                alpha = std::clamp(alpha, 0.f, 1.f);
                auto& spans = out.actors[size_t(s)].face[size_t(ch)].spans;
                for (const auto& existing : spans) {
                    if (tIn < existing.tOut - 1e-5f && existing.tIn < tOut - 1e-5f) return WleStatus::Corrupt;
                }
                spans.push_back({id, ch, mode, tIn, tStart, tEnd, tOut, v, alpha});
                if (id > maxFaceSpanId) maxFaceSpanId = id;
            } else {
                out.readOnlyUnsupported = true;
                if (out.unsupportedReason.empty()) out.unsupportedReason = "unsupported_face_" + kind;
            }
        } else if (rec == "TONGUE") {
            int s = -1;
            std::string kind;
            if (!(ls >> s >> kind) || s < 0 || s >= kMaxActors) return WleStatus::Corrupt;
            if (kind == "KEY") {
                int ch = -1; float t = 0.f, v = 0.f;
                std::string interpTok;
                if (!(ls >> ch >> t >> interpTok >> v)) return WleStatus::Corrupt;
                Interp interp{};
                if (!is_valid_tongue_channel(ch) || !parse_interp_token(interpTok, interp)) return WleStatus::Corrupt;
                if (!std::isfinite(t) || t < 0.f || !std::isfinite(v)) return WleStatus::Corrupt;
                v = clamp_tongue_value(ch, v);
                int scope = 0; float lo = 0.f, hi = 0.f; KeyEase ease{};
                std::string ext;
                if (ls >> ext) {
                    int en = 0;
                    if (ext != "CURVE1" || !(ls >> scope >> lo >> hi >> en >> ease.x1 >> ease.y1 >> ease.x2 >> ease.y2) ||
                        (en != 0 && en != 1)) return WleStatus::Corrupt;
                    ease.enabled = en != 0;
                    if (!valid_key_scope_and_ease(scope, t, lo, hi, ease)) return WleStatus::Corrupt;
                    if (scope == 0) lo = hi = 0.f;
                }
                auto& keys = out.actors[size_t(s)].tongue[size_t(ch)].keys;
                bool merged = false;
                for (auto& k : keys) {
                    if (k.scope == scope && k.lo == lo && k.hi == hi && std::abs(k.time - t) <= kKeyMergeEps) {
                        k.time = t; k.interp = interp; k.value = v; k.ease = ease;
                        merged = true; break;
                    }
                }
                if (!merged) keys.push_back({t, interp, v, scope, lo, hi, ease});
            } else if (kind == "SPAN") {
                uint32_t id = 0; int ch = -1;
                float tIn = 0.f, tStart = 0.f, tEnd = 0.f, tOut = 0.f, v = 0.f;
                if (!(ls >> id >> ch >> tIn >> tStart >> tEnd >> tOut >> v)) return WleStatus::Corrupt;
                if (!is_valid_tongue_channel(ch) || id == 0) return WleStatus::Corrupt;
                if (!std::isfinite(tIn) || !std::isfinite(tStart) || !std::isfinite(tEnd) || !std::isfinite(tOut) ||
                    !std::isfinite(v)) return WleStatus::Corrupt;
                if (tIn < 0.f || tIn > tStart + 1e-5f || tStart > tEnd + 1e-5f || tEnd > tOut + 1e-5f)
                    return WleStatus::Corrupt;
                v = clamp_tongue_value(ch, v);
                auto& spans = out.actors[size_t(s)].tongue[size_t(ch)].spans;
                for (const auto& existing : spans) {
                    if (tIn < existing.tOut - 1e-5f && existing.tIn < tOut - 1e-5f) return WleStatus::Corrupt;
                }
                spans.push_back({id, ch, tIn, tStart, tEnd, tOut, v});
                if (id > maxTongueSpanId) maxTongueSpanId = id;
            } else {
                out.readOnlyUnsupported = true;
                if (out.unsupportedReason.empty()) out.unsupportedReason = "unsupported_tongue_" + kind;
            }
        } else if (rec == "CAM") {
            CameraKey ck{};
            std::string interpTok, modeTok;
            if (!(ls >> ck.time >> interpTok >> modeTok
                     >> ck.pos.x >> ck.pos.y >> ck.pos.z
                     >> ck.distance >> ck.pitch >> ck.yaw >> ck.roll
                     >> ck.fov >> ck.blendWeight))
                return WleStatus::Corrupt;
            if (!parse_interp_token(interpTok, ck.interp) || !parse_camera_mode_token(modeTok, ck.mode))
                return WleStatus::Corrupt;
            if (ck.blendWeight < -1e-4f || ck.blendWeight > 1.0001f) return WleStatus::Corrupt;
            if (ck.mode == CameraMode::Absolute && (ck.distance <= 10.f || ck.fov < 15.9f || ck.fov > 120.1f))
                return WleStatus::Corrupt;
            std::string extension;
            if(ls>>extension){
                if(extension!="CURVE1"||!(ls>>ck.scope>>ck.lo>>ck.hi))return WleStatus::Corrupt;
                for(auto& c:ck.ease)if(!(ls>>c.enabled>>c.x1>>c.y1>>c.x2>>c.y2))return WleStatus::Corrupt;
            }
            if (!sanitize_camera_key(ck)) return WleStatus::Corrupt;
            if (ck.scope == 0) ck.lo = ck.hi = 0.f;
            bool merged = false;
            for (auto& existing : out.cameraKeys) {
                if (existing.same_range(ck) && std::abs(existing.time - ck.time) <= kKeyMergeEps) {
                    existing = ck;
                    merged = true; break;
                }
            }
            if (!merged) out.cameraKeys.push_back(ck);
        } else if (rec == "CAM_SPAN") {
            CameraSpan cs{};
            std::string modeTok;
            int hc = 0;
            if (!(ls >> cs.id >> modeTok >> hc >> cs.tIn >> cs.tStart >> cs.tEnd >> cs.tOut
                     >> cs.pos.x >> cs.pos.y >> cs.pos.z
                     >> cs.distance >> cs.pitch >> cs.yaw >> cs.roll >> cs.fov >> cs.blendWeight))
                return WleStatus::Corrupt;
            if (cs.id == 0 || (hc != 0 && hc != 1) || !parse_camera_mode_token(modeTok, cs.mode))
                return WleStatus::Corrupt;
            cs.hardCut = hc != 0;
            if (cs.blendWeight < -1e-4f || cs.blendWeight > 1.0001f) return WleStatus::Corrupt;
            if (cs.mode == CameraMode::Absolute && (cs.distance <= 10.f || cs.fov < 15.9f || cs.fov > 120.1f))
                return WleStatus::Corrupt;
            if (!sanitize_camera_span(cs)) return WleStatus::Corrupt;
            for (const auto& existing : out.cameraSpans) {
                if (existing.id == cs.id) return WleStatus::Corrupt;
                if (cs.tIn < existing.tOut - 1e-5f && existing.tIn < cs.tOut - 1e-5f) return WleStatus::Corrupt;
            }
            out.cameraSpans.push_back(cs);
            if (cs.id > maxCameraSpanId) maxCameraSpanId = cs.id;
        } else {
            // Preserve read-only view for future unknown record types; never overwrite.
            out.readOnlyUnsupported = true;
            if (out.unsupportedReason.empty()) out.unsupportedReason = "unsupported_record_" + rec;
        }
    }
    if (!gotHeader) return WleStatus::Corrupt;
    out.nextSpanId = maxSpanId + 1u;
    out.nextContactId = maxContactId + 1u;
    out.nextFaceSpanId = maxFaceSpanId + 1u;
    out.nextTongueSpanId = maxTongueSpanId + 1u;
    out.nextCameraSpanId = maxCameraSpanId + 1u;
    for (auto& c : out.contacts) {
        if (!c.keys.empty() && !sanitize_contact(c)) return WleStatus::Corrupt;
    }
    std::sort(out.contacts.begin(), out.contacts.end(), [](const ContactLock& a, const ContactLock& b) {
        if (a.sourceActor != b.sourceActor) return a.sourceActor < b.sourceActor;
        if (a.sourceLimb != b.sourceLimb) return a.sourceLimb < b.sourceLimb;
        if (a.start != b.start) return a.start < b.start;
        return a.id < b.id;
    });
    std::sort(out.cameraKeys.begin(), out.cameraKeys.end(), key_sort_less<CameraKey>);
    std::sort(out.cameraSpans.begin(), out.cameraSpans.end(),
              [](const CameraSpan& a, const CameraSpan& b) { return a.tIn < b.tIn; });
    for (auto& a : out.actors) {
        for (auto& tr : a.pose) {
            std::sort(tr.keys.begin(), tr.keys.end(), key_sort_less<PoseKey>);
            std::sort(tr.spans.begin(), tr.spans.end(), [](const PoseSpan& x, const PoseSpan& y) { return x.tIn < y.tIn; });
        }
        for (auto& tr : a.face) {
            std::sort(tr.keys.begin(), tr.keys.end(), key_sort_less<FaceKey>);
            std::sort(tr.spans.begin(), tr.spans.end(), [](const FaceSpan& x, const FaceSpan& y) { return x.tIn < y.tIn; });
        }
        for (auto& tr : a.tongue) {
            std::sort(tr.keys.begin(), tr.keys.end(), key_sort_less<TongueKey>);
            std::sort(tr.spans.begin(), tr.spans.end(), [](const TongueSpan& x, const TongueSpan& y) { return x.tIn < y.tIn; });
        }
    }
    return out.readOnlyUnsupported ? WleStatus::ReadOnlyUnsupported : WleStatus::Ok;
}

inline std::filesystem::path edits_dir(const std::filesystem::path& dancesDir) {
    return dancesDir / L"edits";
}
inline std::filesystem::path wle_path(const std::filesystem::path& dancesDir, const std::string& editId) {
    return edits_dir(dancesDir) / (std::wstring(editId.begin(), editId.end()) + L".wle");
}
inline std::filesystem::path wle_backup_path(const std::filesystem::path& dancesDir, const std::string& editId) {
    auto p = wle_path(dancesDir, editId);
    p += L".bak";
    return p;
}

inline WleStatus load_wle_file(const std::filesystem::path& filePath, TimelineEdit& out) {
    namespace fs = std::filesystem;
    out = TimelineEdit{};
    std::error_code ec;
    if (!fs::is_regular_file(filePath, ec)) return WleStatus::MissingFile;
    const auto sz = fs::file_size(filePath, ec);
    if (ec) return WleStatus::IoError;
    if (sz > kMaxWleBytes) return WleStatus::Oversized;
    std::ifstream file(filePath, std::ios::binary);
    if (!file) return WleStatus::IoError;
    std::string data(static_cast<size_t>(sz), '\0');
    if (sz > 0 && !file.read(data.data(), static_cast<std::streamsize>(sz))) return WleStatus::IoError;
    return parse_wle(data, out);
}

// Crash-safe paired load: verifies WLE saveGen against WLP3's expectedGen.
// If a previous crash occurred between replacing .wle and replacing projects-v1.txt,
// automatically recovers the matching backup from .wle.bak.
inline WleStatus load_wle_for_project(const std::filesystem::path& dancesDir,
                                      const std::string& editId,
                                      uint64_t expectedGen,
                                      TimelineEdit& out) {
    out = TimelineEdit{};
    if (editId.empty()) return WleStatus::Ok;
    if (!valid_edit_id(editId)) return WleStatus::Corrupt;
    const auto primary = wle_path(dancesDir, editId);
    const auto backup = wle_backup_path(dancesDir, editId);
    TimelineEdit candidate{};
    const WleStatus st = load_wle_file(primary, candidate);
    const bool usablePrimary = (st == WleStatus::Ok || st == WleStatus::ReadOnlyUnsupported);
    if (usablePrimary && (expectedGen == 0 || candidate.saveGen == expectedGen)) {
        out = std::move(candidate);
        return st;
    }
    if (expectedGen > 0) {
        TimelineEdit bak{};
        const WleStatus bst = load_wle_file(backup, bak);
        if ((bst == WleStatus::Ok || bst == WleStatus::ReadOnlyUnsupported) && bak.saveGen == expectedGen) {
            out = std::move(bak);
            return WleStatus::RecoveredFromBackup;
        }
    }
    if (usablePrimary) {
        out = std::move(candidate);
        return st;
    }
    return st;
}

inline WleStatus write_wle_atomic(const std::filesystem::path& dancesDir,
                                  const std::string& editId,
                                  const TimelineEdit& edit,
                                  uint64_t newGen,
                                  bool& hadPrevious) {
    namespace fs = std::filesystem;
    hadPrevious = false;
    if (edit.readOnlyUnsupported) return WleStatus::ReadOnlyUnsupported;
    if (!valid_edit_id(editId)) return WleStatus::Corrupt;
    const std::string payload = serialize_wle(edit, newGen);
    if (payload.size() > kMaxWleBytes) return WleStatus::Oversized;
    std::error_code ec;
    const auto dir = edits_dir(dancesDir);
    fs::create_directories(dir, ec);
    if (ec) return WleStatus::IoError;
    const auto dest = wle_path(dancesDir, editId);
    const auto bak = wle_backup_path(dancesDir, editId);
    auto tmp = dest; tmp += L".tmp";
    if (fs::is_regular_file(dest, ec)) {
        hadPrevious = true;
        fs::copy_file(dest, bak, fs::copy_options::overwrite_existing, ec);
        if (ec) return WleStatus::IoError;
    }
    {
        std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
        if (!file) return WleStatus::IoError;
        file.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        file.flush();
        if (!file) { file.close(); fs::remove(tmp, ec); return WleStatus::IoError; }
    }
    fs::rename(tmp, dest, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return WleStatus::IoError;
    }
    return WleStatus::Ok;
}

inline void rollback_wle_after_index_fail(const std::filesystem::path& dancesDir,
                                          const std::string& editId,
                                          bool hadPrevious) noexcept {
    namespace fs = std::filesystem;
    if (!valid_edit_id(editId)) return;
    std::error_code ec;
    const auto dest = wle_path(dancesDir, editId);
    const auto bak = wle_backup_path(dancesDir, editId);
    if (hadPrevious && fs::is_regular_file(bak, ec)) {
        fs::copy_file(bak, dest, fs::copy_options::overwrite_existing, ec);
    } else if (!hadPrevious) {
        fs::remove(dest, ec);
    }
}

} // namespace wuwa_live_timeline
