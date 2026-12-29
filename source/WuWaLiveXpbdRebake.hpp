#pragma once
// Stage 3B: Single Source of Truth XPBD Rebake Cache Key, Pre-Evaluated WXR1 Exporter,
// WFC4 Verifier/Loader, and Safe Recalculable Cache Cleanup.
// Keeps xpbd/cpp/xpbd_solver.cpp 100% frozen while guaranteeing playback == solver body pose.
#include "WuWaLiveXpbdIo.hpp"
#include "WuWaLiveNativeBones.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace wuwa_live_rebake {

namespace fs = std::filesystem;
namespace pose = wuwa_live_pose;
namespace dance = wuwa_live_dance;
namespace tl = wuwa_live_timeline;
namespace nb = wuwa_live_native_bones;

inline constexpr uint32_t kRebakeAlgoVer = 1u;

struct GroupPoseHash {
    int groupIndex{-1};
    int sideCount{};
    int slots[2]{-1, -1};
    int models[2]{-1, -1};
    bool hasBodyDelta{};
    bool anyMirrored{};
    bool allNative{};
    bool supported{};
    uint64_t hash{};
    std::string hash16;
    std::string unsupportedReason;
};

inline std::string format_hex16(uint64_t h) {
    char buf[17]{};
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf, 16);
}

inline void hash_u32(uint64_t& h, uint32_t v) noexcept {
    h = wuwa_live_wxr1::fnv1a_update(h, &v, sizeof(v));
}
inline void hash_i32(uint64_t& h, int32_t v) noexcept {
    h = wuwa_live_wxr1::fnv1a_update(h, &v, sizeof(v));
}
inline void hash_f32(uint64_t& h, float v) noexcept {
    if (v == 0.f) v = 0.f; // canonicalize -0.0f
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    hash_u32(h, bits);
}
inline void hash_str(uint64_t& h, const std::string& s) noexcept {
    hash_u32(h, static_cast<uint32_t>(s.size()));
    if (!s.empty()) h = wuwa_live_wxr1::fnv1a_update(h, s.data(), s.size());
}

// Compute exact body-input dependency closure & poseHash for one Ensemble group (1 or 2 actors).
// Includes: model, source clip skirt_name, frames, ownStage, mirrored, pose/magnet edits, and
// recursive ContactLock target-actor body dependencies.
// Excludes: facial expressions, tongue, camera keys/spans, and viewport visibility.
inline GroupPoseHash compute_group_pose_hash(const dance::Ensemble& ens, int groupIndex,
                                             const tl::TimelineEdit* edit,
                                             const bool mirrors[dance::max_cast],
                                             const nb::DuoPose::CastWorlds* castWorlds = nullptr) {
    GroupPoseHash out{};
    out.groupIndex = groupIndex;
    for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
        const auto& m = ens.members[size_t(k)];
        if (m.groupIndex != groupIndex) continue;
        if (m.clipSide >= 0 && m.clipSide < 2 && out.slots[m.clipSide] < 0) {
            out.slots[m.clipSide] = k;
            out.models[m.clipSide] = m.model;
            out.sideCount = (std::max)(out.sideCount, m.clipSide + 1);
        }
    }
    if (out.sideCount <= 0 || out.slots[0] < 0) {
        out.unsupportedReason = "empty_group";
        return out;
    }
    const auto& m0 = ens.members[size_t(out.slots[0])];
    if (!m0.clip) {
        out.unsupportedReason = "no_clip";
        return out;
    }
    if (out.sideCount == 2 && (out.slots[1] < 0 || !ens.members[size_t(out.slots[1])].clip)) {
        out.unsupportedReason = "incomplete_pair";
        return out;
    }
    if (m0.clip->cloth_baked) {
        out.unsupportedReason = "cloth_baked";
        return out;
    }
    bool allNat = true;
    for (int s = 0; s < out.sideCount; ++s) {
        if (!(ens.nativeMask & (1 << out.slots[s]))) allNat = false;
        if (mirrors && mirrors[out.slots[s]]) out.anyMirrored = true;
    }
    out.allNative = allNat;
    const int lead = out.models[0];
    const int reply = out.sideCount == 2 ? out.models[1] : -1;
    if (allNat) {
        out.supported = false;
        out.unsupportedReason = "native39_realtime";
    } else if (!m0.clip->xpbd_fabric || m0.clip->fabric_path.empty() || !dance::xpbd_ready_for(lead, reply)) {
        out.supported = false;
        out.unsupportedReason = "no_xpbd_assets";
    } else if (edit && edit->readOnlyUnsupported) {
        out.supported = false;
        out.unsupportedReason = "readonly_edit";
    } else {
        out.supported = true;
    }

    // Build contact dependency closure over Ensemble actors [0..ens.count-1]
    std::array<bool, dance::max_cast> inClosure{};
    for (int s = 0; s < out.sideCount; ++s) inClosure[size_t(out.slots[s])] = true;
    if (edit && !edit->contacts.empty()) {
        bool changed = true;
        while (changed) {
            changed = false;
            for (const auto& c : edit->contacts) {
                if (!c.enabled) continue;
                if (c.sourceActor < 0 || c.sourceActor >= ens.count) continue;
                if (!inClosure[size_t(c.sourceActor)]) continue;
                if (c.targetType == tl::ContactTargetType::ActorAnchor &&
                    c.targetActor >= 0 && c.targetActor < ens.count &&
                    !inClosure[size_t(c.targetActor)]) {
                    inClosure[size_t(c.targetActor)] = true;
                    changed = true;
                }
            }
        }
    }

    // Determine whether any body input differs from the unedited base clip
    bool bodyDelta = out.anyMirrored;
    if (edit) {
        for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
            if (!inClosure[size_t(k)]) continue;
            const auto& a = edit->actors[size_t(k)];
            if (a.poseEnabled && a.has_pose_keys_or_spans()) bodyDelta = true;
            if (!a.magnetEnabled[0] || !a.magnetEnabled[1]) bodyDelta = true;
        }
        for (const auto& c : edit->contacts) {
            if (!c.enabled) continue;
            if (c.sourceActor >= 0 && c.sourceActor < ens.count && inClosure[size_t(c.sourceActor)])
                bodyDelta = true;
        }
    }
    out.hasBodyDelta = bodyDelta;

    uint64_t h = 14695981039346656037ull;
    hash_u32(h, kRebakeAlgoVer);
    hash_i32(h, out.sideCount);
    hash_i32(h, m0.clip->frames);
    hash_i32(h, lead);
    hash_i32(h, reply);
    hash_str(h, m0.clip->skirt_name());
    for (int s = 0; s < out.sideCount; ++s) {
        const auto& ms = ens.members[size_t(out.slots[s])];
        hash_i32(h, ms.model);
        hash_i32(h, ms.ownStage ? 1 : 0);
        hash_i32(h, (mirrors && mirrors[out.slots[s]]) ? 1 : 0);
    }
    // Quantize relative stage placement when duet uses ownStage so separate placement changes invalidate cleanly
    if (out.sideCount == 2 && castWorlds &&
        (ens.members[size_t(out.slots[0])].ownStage || ens.members[size_t(out.slots[1])].ownStage)) {
        const auto& w0 = castWorlds->world[size_t(out.slots[0])];
        const auto& w1 = castWorlds->world[size_t(out.slots[1])];
        const pose::Q stage0 = pose::unit(w0.rotation * m0.clip->parts[0].basis);
        const pose::Q inv0 = pose::inverse(stage0);
        const pose::V3 relP = pose::rotate(inv0, pose::V3{float(w1.x - w0.x), float(w1.y - w0.y), float(w1.z - w0.z)});
        const pose::Q relQ = pose::unit(inv0 * w1.rotation);
        const pose::V3 fwd = pose::rotate(relQ, pose::V3{1.f, 0.f, 0.f});
        const float relYawDeg = std::atan2(fwd.y, fwd.x) / pose::radians;
        hash_i32(h, int32_t(std::lround(relP.x * 10.f)));
        hash_i32(h, int32_t(std::lround(relP.y * 10.f)));
        hash_i32(h, int32_t(std::lround(relP.z * 10.f)));
        hash_i32(h, int32_t(std::lround(relYawDeg * 20.f)));
    }
    if (edit) {
        for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
            if (!inClosure[size_t(k)]) continue;
            const auto& mk = ens.members[size_t(k)];
            const auto& ak = edit->actors[size_t(k)];
            hash_i32(h, k);
            hash_i32(h, mk.model);
            hash_i32(h, mk.clipSide);
            hash_i32(h, mk.ownStage ? 1 : 0);
            hash_i32(h, (mirrors && mirrors[k]) ? 1 : 0);
            if (mk.clip) hash_str(h, mk.clip->skirt_name());
            hash_i32(h, ak.poseEnabled ? 1 : 0);
            hash_i32(h, ak.magnetEnabled[0] ? 1 : 0);
            hash_i32(h, ak.magnetEnabled[1] ? 1 : 0);
            if (ak.poseEnabled) {
                for (int ch = 0; ch < tl::kNumPoseChannels; ++ch) {
                    const auto& tr = ak.pose[size_t(ch)];
                    if (tr.empty()) continue;
                    hash_i32(h, ch);
                    hash_u32(h, static_cast<uint32_t>(tr.keys.size()));
                    for (const auto& ky : tr.keys) {
                        hash_f32(h, ky.time);
                        hash_u32(h, static_cast<uint32_t>(ky.interp));
                        hash_f32(h, ky.value.x); hash_f32(h, ky.value.y); hash_f32(h, ky.value.z);
                        if (ky.scope != 0 || ky.ease.enabled) {
                            hash_u32(h, 0x53435031u);
                            hash_i32(h, ky.scope);
                            hash_f32(h, ky.lo); hash_f32(h, ky.hi);
                            hash_u32(h, ky.ease.enabled ? 1u : 0u);
                            hash_f32(h, ky.ease.x1); hash_f32(h, ky.ease.y1);
                            hash_f32(h, ky.ease.x2); hash_f32(h, ky.ease.y2);
                        }
                    }
                    hash_u32(h, static_cast<uint32_t>(tr.spans.size()));
                    for (const auto& sp : tr.spans) {
                        hash_f32(h, sp.tIn); hash_f32(h, sp.tStart);
                        hash_f32(h, sp.tEnd); hash_f32(h, sp.tOut);
                        hash_f32(h, sp.target.x); hash_f32(h, sp.target.y); hash_f32(h, sp.target.z);
                    }
                }
            }
        }
        // Hash all enabled contacts inside closure (note: edit->contacts is deterministically sorted!)
        for (const auto& c : edit->contacts) {
            if (!c.enabled) continue;
            if (c.sourceActor < 0 || c.sourceActor >= ens.count || !inClosure[size_t(c.sourceActor)]) continue;
            hash_i32(h, c.sourceActor);
            hash_u32(h, static_cast<uint32_t>(c.sourceLimb));
            hash_f32(h, c.sourceLocalOffset.x); hash_f32(h, c.sourceLocalOffset.y); hash_f32(h, c.sourceLocalOffset.z);
            hash_u32(h, static_cast<uint32_t>(c.targetType));
            hash_i32(h, c.targetActor);
            hash_u32(h, static_cast<uint32_t>(c.targetAnchor));
            hash_f32(h, c.targetOffset.x); hash_f32(h, c.targetOffset.y); hash_f32(h, c.targetOffset.z);
            hash_f32(h, c.start); hash_f32(h, c.end);
            hash_f32(h, c.fadeIn); hash_f32(h, c.fadeOut);
            hash_f32(h, c.strength);
            if (!c.keys.empty()) {
                hash_u32(h, 0x434B4559u);
                hash_u32(h, static_cast<uint32_t>(c.keys.size()));
                for (const auto& ck : c.keys) {
                    hash_f32(h, ck.time);
                    hash_u32(h, static_cast<uint32_t>(ck.interp));
                    hash_f32(h, ck.strength);
                    hash_f32(h, ck.sourceLocalOffset.x); hash_f32(h, ck.sourceLocalOffset.y); hash_f32(h, ck.sourceLocalOffset.z);
                    hash_f32(h, ck.targetOffset.x); hash_f32(h, ck.targetOffset.y); hash_f32(h, ck.targetOffset.z);
                    if (ck.ease.enabled) {
                        hash_u32(h, 1u);
                        hash_f32(h, ck.ease.x1); hash_f32(h, ck.ease.y1);
                        hash_f32(h, ck.ease.x2); hash_f32(h, ck.ease.y2);
                    }
                }
            }
        }
    }
    out.hash = h;
    out.hash16 = format_hex16(h);
    return out;
}

inline fs::path rebake_cache_path(const fs::path& baseFabricPath, uint64_t poseHash) {
    if (baseFabricPath.empty()) return {};
    const std::string h16 = format_hex16(poseHash);
    const std::wstring wh(h16.begin(), h16.end());
    return baseFabricPath.parent_path() / (L"edit_" + baseFabricPath.stem().wstring() + L"_" + wh + L".wfc");
}

struct XpaBoneRecord {
    int32_t p, k, branch;
    float depth;
    float q[4], t[3], g[4], x[3], scale[3], tip[3];
};
static_assert(sizeof(XpaBoneRecord) == 96);

inline bool load_xpa_bones(const fs::path& xpaPath, int expectedModel, int expectedCount,
                           std::vector<XpaBoneRecord>& out) {
    std::ifstream in(xpaPath, std::ios::binary);
    if (!in) return false;
    int32_t hdr[6]{};
    if (!in.read(reinterpret_cast<char*>(hdr), 24)) return false;
    if (hdr[0] != 0x31415058 || hdr[1] != expectedModel || hdr[2] != expectedCount) return false;
    out.resize(static_cast<size_t>(expectedCount));
    return bool(in.read(reinterpret_cast<char*>(out.data()),
                        static_cast<std::streamsize>(out.size() * sizeof(XpaBoneRecord))));
}

inline bool build_cross_rig_from_xpa(const fs::path& xpaDir, int model, const dance::Part& part,
                                     nb::CrossRig& outRig, std::vector<pose::Transform>* outBindWorld = nullptr) {
    if (model < 0 || model >= int(std::size(pose::detail_rigs))) return false;
    std::vector<XpaBoneRecord> xb;
    if (!load_xpa_bones(xpaDir / (L"model_" + std::to_wstring(model) + L".xpa"), model, part.count, xb))
        return false;
    outRig = {};
    outRig.mesh = 0x1000u + uintptr_t(model);
    outRig.asset = 0x2000u + uintptr_t(model);
    outRig.count = part.count;
    outRig.mapped_count = int(nb::cross_bones);
    const auto& rig = pose::detail_rigs[size_t(model)];
    outRig.index[0] = part.indices[0];
    outRig.index[1] = part.indices[1];
    for (size_t i = 0; i < pose::slots; ++i) outRig.index[2 + i] = rig.mapped[i];

    std::vector<pose::Transform> bindW(static_cast<size_t>(part.count));
    for (int j = 0; j < part.count; ++j) {
        const auto& b = xb[size_t(j)];
        bindW[size_t(j)].rotation = pose::unit(pose::Q{b.g[0], b.g[1], b.g[2], b.g[3]});
        bindW[size_t(j)].position = {b.x[0], b.x[1], b.x[2]};
        bindW[size_t(j)].scale = {b.scale[0], b.scale[1], b.scale[2]};
    }
    for (size_t i = 0; i < nb::cross_bones; ++i) {
        outRig.reference[i] = bindW[size_t(outRig.index[i])];
        if (i == 0) { outRig.parent[i] = -1; continue; }
        int cur = xb[size_t(outRig.index[i])].p;
        int found = -1;
        while (cur >= 0) {
            for (size_t k = 0; k < i; ++k) {
                if (outRig.index[k] == cur) { found = int(k); break; }
            }
            if (found >= 0) break;
            cur = xb[size_t(cur)].p;
        }
        outRig.parent[i] = found;
    }
    const int pHead = xb[size_t(outRig.index[7])].p;
    if (pHead >= 0 && pHead != outRig.index[6] && xb[size_t(pHead)].p == outRig.index[6])
        outRig.upper_neck = pHead;
    if (outBindWorld) *outBindWorld = std::move(bindW);
    return true;
}

// Evaluate every frame of one Ensemble group (1 or 2 actors, incl. cross-actor 1C contacts & mirroring)
// using the EXACT playback body evaluator, then write WXR1 for xpbd_solver.exe!
// For unedited non-ownStage non-mirrored inputs, restores original clip.parts[s].basis component space
// so unedited WXR1 matches legacy native_clip_io bit-for-bit (CLOTH_MAX_DIFF == 0.000000).
inline bool export_group_wxr1(const dance::Ensemble& ens, int groupIndex,
                              const tl::TimelineEdit* edit,
                              const bool mirrors[dance::max_cast],
                              const nb::DuoPose::CastWorlds* castWorlds,
                              const fs::path& xpaDir,
                              const fs::path& outWxrPath,
                              std::string& err,
                              const std::atomic<bool>* cancelFlag = nullptr) {
    const auto key = compute_group_pose_hash(ens, groupIndex, edit, mirrors, castWorlds);
    if (key.sideCount <= 0 || key.slots[0] < 0) { err = "invalid group"; return false; }
    const auto& leadMember = ens.members[size_t(key.slots[0])];
    const auto& clip = *leadMember.clip;
    const int frames = clip.frames;
    const int sides = key.sideCount;

    // Identify all actors involved (this group + any contact lock target closure actors)
    std::array<bool, dance::max_cast> activeActors{};
    for (int s = 0; s < sides; ++s) activeActors[size_t(key.slots[s])] = true;
    const bool hasContacts = edit && !edit->contacts.empty();
    if (hasContacts) {
        bool changed = true;
        while (changed) {
            changed = false;
            for (const auto& c : edit->contacts) {
                if (!c.enabled || c.sourceActor < 0 || c.sourceActor >= ens.count) continue;
                if (!activeActors[size_t(c.sourceActor)]) continue;
                if (c.targetType == tl::ContactTargetType::ActorAnchor &&
                    c.targetActor >= 0 && c.targetActor < ens.count &&
                    !activeActors[size_t(c.targetActor)]) {
                    activeActors[size_t(c.targetActor)] = true;
                    changed = true;
                }
            }
        }
    }

    nb::DuoPose::CastWorlds worlds{};
    if (castWorlds) {
        worlds = *castWorlds;
    } else {
        for (int k = 0; k < dance::max_cast; ++k)
            worlds.world[size_t(k)] = {0., 0., 0., {0.f, 0.f, 0.f, 1.f}, {1.f, 1.f, 1.f}};
    }
    const bool anyOwnStage = leadMember.ownStage || (sides == 2 && ens.members[size_t(key.slots[1])].ownStage);
    const bool useUnifiedStage = anyOwnStage || key.anyMirrored || hasContacts;

    // Load XPA bind poses & CrossRigs for all active actors
    std::array<nb::CrossRig, dance::max_cast> rigs{};
    std::array<std::vector<pose::Transform>, dance::max_cast> bindWorlds{};
    for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
        if (!activeActors[size_t(k)]) continue;
        const auto& mk = ens.members[size_t(k)];
        if (!mk.clip) { err = "missing member clip"; return false; }
        const auto& pk = mk.clip->parts[mk.clipSide];
        if (!build_cross_rig_from_xpa(xpaDir, mk.model, pk, rigs[size_t(k)], &bindWorlds[size_t(k)])) {
            // Fallback bind world from clip.parts.bind if external contact target lacks XPA (target isn't baked)
            if (k == key.slots[0] || (sides == 2 && k == key.slots[1])) {
                err = "missing XPA for model " + std::to_string(mk.model);
                return false;
            }
            const int n = pk.count;
            std::vector<pose::Transform> loc(static_cast<size_t>(n));
            for (int j = 0; j < n; ++j) loc[size_t(j)] = {pose::Q{}, pk.bind[size_t(j)], 0, {1, 1, 1}, 0};
            bindWorlds[size_t(k)].resize(static_cast<size_t>(n));
            tl::assemble_component_pose(loc.data(), bindWorlds[size_t(k)].data(),
                dance::fabric_parents + dance::fabric_starts[mk.model], n);
        }
    }

    wuwa_live_wxr1::Wxr1Data wxr{};
    wxr.frames = frames;
    wxr.sides = sides;
    for (int s = 0; s < sides; ++s) {
        const auto& ms = ens.members[size_t(key.slots[s])];
        wxr.models[s] = ms.model;
        wxr.counts[s] = clip.parts[s].count;
        const pose::Q b = useUnifiedStage ? pose::Q{0.f, 0.f, 0.f, 1.f} : pose::unit(clip.parts[s].basis);
        wxr.basis[s][0] = b.x; wxr.basis[s][1] = b.y; wxr.basis[s][2] = b.z; wxr.basis[s][3] = b.w;
        wxr.roots[s].resize(size_t(frames) * 3u);
        wxr.quats[s].resize(size_t(frames) * size_t(wxr.counts[s]) * 4u);
    }

    std::array<dance::LiveFabric, dance::max_cast> fabrics{};
    std::array<std::vector<pose::Transform>, dance::max_cast> locals{};
    std::array<std::vector<pose::Transform>, dance::max_cast> compWorlds{};
    for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
        if (!activeActors[size_t(k)]) continue;
        const auto& mk = ens.members[size_t(k)];
        const int n = mk.clip->parts[mk.clipSide].count;
        locals[size_t(k)].resize(static_cast<size_t>(n));
        compWorlds[size_t(k)].resize(static_cast<size_t>(n));
    }

    bool isNative[dance::max_cast]{};
    bool mirrorArr[dance::max_cast]{};
    for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
        isNative[k] = false;
        mirrorArr[k] = mirrors ? mirrors[k] : false;
    }

    const auto& groupOrigin = worlds.world[size_t(key.slots[0])];
    const pose::Q groupStageQ = pose::unit(groupOrigin.rotation * clip.parts[0].basis);
    const pose::Q invGroupStage = pose::inverse(groupStageQ);

    // Stage origin for 1C contact solver matches ensemble lead (world[0], members[0].clip->parts[0].basis)
    const auto& ensLead = ens.members[0];
    const auto& ensOrigin = worlds.world[0];
    const pose::Q ensStageQ = pose::unit(ensOrigin.rotation * ensLead.clip->parts[ensLead.clipSide].basis);
    const pose::Q invEnsStage = pose::inverse(ensStageQ);

    for (int f = 0; f < frames; ++f) {
        if ((f & 15) == 0 && cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
            err = "cancel";
            return false;
        }
        const float timeSec = float(f) / 60.f;
        float contactSup[tl::kMaxActors][2]{};
        if (hasContacts) {
            tl::compute_contact_hand_suppression(edit, ens.count, mirrorArr, isNative, timeSec, contactSup);
        }

        // Pass 1: exact integer-frame playback base pose (eliminates float(f)/60.f*60.f 1-ULP frame rollback
        // & bind[0] round-trip noise!) -> applyEdit -> mirror_dance -> passive hand magnet (cloth=false).
        std::array<bool, dance::max_cast> rootTouched{};
        for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
            if (!activeActors[size_t(k)]) continue;
            const auto& mk = ens.members[size_t(k)];
            const auto& ck = *mk.clip;
            const int cSide = mk.clipSide;
            const auto& pk = ck.parts[cSide];
            const int n = pk.count;
            const int fClamped = std::clamp(f, 0, ck.frames - 1);
            const float* src = pk.at(fClamped);
            auto& dst = locals[size_t(k)];

            nb::choreography::Frame fr{};
            fr.time = (std::min)(timeSec, ck.duration());
            fr.generation = 1;
            const int peerIdx = (ck.sides() == 2 && cSide == 0 && k + 1 < ens.count) ? (k + 1) : k;
            if (useUnifiedStage) {
                fr.world[0] = worlds.world[size_t(mk.groupLead)];
                fr.world[1] = worlds.world[size_t(peerIdx)];
            } else {
                fr.world[0] = {0., 0., 0., {0.f, 0.f, 0.f, 1.f}, {1.f, 1.f, 1.f}};
                fr.world[1] = {0., 0., 0., {0.f, 0.f, 0.f, 1.f}, {1.f, 1.f, 1.f}};
            }

            // Exact integer-frame equivalent of Clip::apply(..., firstPerson=true)
            const auto& wk = fr.world[cSide];
            const auto& org = mk.ownStage ? wk : fr.world[0];
            const pose::Q stageQ = org.rotation * (mk.ownStage ? pk.basis : ck.parts[0].basis);
            const pose::Q relative = mk.ownStage ? pose::Q{} : (pose::inverse(wk.rotation) * stageQ * pose::inverse(pk.basis));
            const pose::V3 shift = mk.ownStage ? pose::V3{} : pose::V3{float(org.x - wk.x), float(org.y - wk.y), float(org.z - wk.z)};
            const bool identityRel = !useUnifiedStage && (cSide == 0 || mk.ownStage);
            for (int j = 0; j < n; ++j) {
                const int qi = 3 + 4 * j;
                const pose::Q q{src[qi], src[qi + 1], src[qi + 2], src[qi + 3]};
                if (j == 0) {
                    if (identityRel) {
                        dst[0] = {q, pk.bind[0] + pose::V3{src[0], src[1], src[2] + ck.height(cSide, k)}, 0, {1.f, 1.f, 1.f}, 0};
                    } else {
                        dst[0] = {relative * q,
                                  pose::rotate(pose::inverse(wk.rotation), shift + pose::V3{0.f, 0.f, ck.height(cSide, k)}) +
                                  pose::rotate(relative, pk.bind[0] + pose::V3{src[0], src[1], src[2]}),
                                  0, {1.f, 1.f, 1.f}, 0};
                    }
                } else {
                    dst[size_t(j)] = {q, pk.bind[size_t(j)], 0, {1.f, 1.f, 1.f}, 0};
                }
            }

            // Apply Stage 1B timeline pose edits (manual joints + root pos/yaw)
            if (edit) {
                const auto ep = tl::eval_actor_pose(edit, k, fr.time);
                if (ep.active) {
                    const pose::Q stageToComp = pose::unit(pose::inverse(wk.rotation) * stageQ);
                    tl::apply_pose_to_local(dst.data(), n, pose::detail_rigs[size_t(mk.model)].mapped.data(), ep, stageToComp);
                    if (ep.rootPos.x != 0.f || ep.rootPos.y != 0.f || ep.rootPos.z != 0.f || ep.rootYaw != 0.f)
                        rootTouched[size_t(k)] = true;
                }
            }

            // Apply mirror if enabled
            if (mirrorArr[k]) {
                if (!nb::DuoPose::mirror_dance(rigs[size_t(k)], ck, fr, cSide, dst.data(), mk.ownStage)) {
                    err = "mirror_dance failed at frame " + std::to_string(f);
                    return false;
                }
                rootTouched[size_t(k)] = true;
            }

            // Apply passive two-person hand magnet when duet is shared-origin & unmirrored
            if (ck.sides() == 2 && !mk.ownStage && !mirrorArr[k]) {
                const int peerSlot = (cSide == 0 ? k + 1 : k - 1);
                const float* mySup = hasContacts ? contactSup[k] : nullptr;
                const float* peSup = (hasContacts && peerSlot >= 0 && peerSlot < ens.count) ? contactSup[peerSlot] : nullptr;
                (void)fabrics[size_t(k)].apply(ck, fr, cSide, dst.data(), false /* cloth=false */,
                    mk.ownStage, true, edit, k, peerSlot, mySup, peSup);
            }
        }

        // Pass 2: solve 1C Contact Locks across active actor closure
        if (hasContacts) {
            tl::ContactActorView views[dance::max_cast]{};
            for (int k = 0; k < ens.count && k < dance::max_cast; ++k) {
                if (!activeActors[size_t(k)]) continue;
                const auto& mk = ens.members[size_t(k)];
                auto& vw = views[k];
                vw.valid = true;
                vw.isNative = false;
                vw.mirrored = mirrorArr[k];
                vw.parents = dance::fabric_parents + dance::fabric_starts[mk.model];
                vw.mapped = pose::detail_rigs[size_t(mk.model)].mapped.data();
                vw.bind = bindWorlds[size_t(k)].data();
                vw.boneCount = mk.clip->parts[mk.clipSide].count;
                vw.local = locals[size_t(k)].data();
                vw.compWorld = compWorlds[size_t(k)].data();
                tl::assemble_component_pose(vw.local, vw.compWorld, vw.parents, vw.boneCount);
                const auto& wk = worlds.world[size_t(k)];
                vw.stageShift = pose::rotate(invEnsStage,
                    pose::V3{float(wk.x - ensOrigin.x), float(wk.y - ensOrigin.y), float(wk.z - ensOrigin.z)});
                vw.stageRot = pose::unit(invEnsStage * wk.rotation);
                vw.stageScale = wk.scale;
            }
            tl::solve_stage_contacts(edit, timeSec, views, ens.count, nullptr, true);
        }

        // Pack group sides into WXR1 (preserving exact bit-identical floats for unedited frames!)
        for (int s = 0; s < sides; ++s) {
            const int slot = key.slots[s];
            const auto& loc = locals[size_t(slot)];
            const auto& ps = clip.parts[s];
            const int n = ps.count;
            const float* origSrc = ps.at(std::clamp(f, 0, frames - 1));
            pose::V3 rootOff{};
            pose::Q rootRot{};
            if (useUnifiedStage) {
                const auto& ws = worlds.world[size_t(slot)];
                const pose::V3 shift{float(ws.x - groupOrigin.x), float(ws.y - groupOrigin.y), float(ws.z - groupOrigin.z)};
                const pose::V3 stageRootPos = pose::rotate(invGroupStage, shift + pose::rotate(ws.rotation, loc[0].position));
                rootOff = stageRootPos - ps.bind[0];
                rootRot = pose::unit(invGroupStage * ws.rotation * loc[0].rotation);
            } else if (s == 0 && !rootTouched[size_t(slot)]) {
                rootOff = {origSrc[0], origSrc[1], origSrc[2] + clip.height(0, slot)};
                rootRot = loc[0].rotation;
            } else {
                const pose::Q rel = s == 0 ? pose::Q{0.f, 0.f, 0.f, 1.f}
                                           : pose::unit(clip.parts[0].basis * pose::inverse(ps.basis));
                const pose::Q invRel = pose::inverse(rel);
                rootOff = pose::rotate(invRel, loc[0].position) - ps.bind[0];
                rootRot = pose::unit(invRel * loc[0].rotation);
            }
            float* rDst = &wxr.roots[s][size_t(f) * 3u];
            rDst[0] = rootOff.x; rDst[1] = rootOff.y; rDst[2] = rootOff.z;
            float* qDst = &wxr.quats[s][size_t(f) * size_t(n) * 4u];
            qDst[0] = rootRot.x; qDst[1] = rootRot.y; qDst[2] = rootRot.z; qDst[3] = rootRot.w;
            for (int j = 1; j < n; ++j) {
                const pose::Q q = loc[size_t(j)].rotation;
                qDst[size_t(j) * 4u + 0] = q.x;
                qDst[size_t(j) * 4u + 1] = q.y;
                qDst[size_t(j) * 4u + 2] = q.z;
                qDst[size_t(j) * 4u + 3] = q.w;
            }
        }
    }

    return wuwa_live_wxr1::write_wxr1(outWxrPath, wxr, err);
}

// Validate & load a WFC4 rebake cache file WITHOUT mutating the source Clip (100% immutable clip safety!).
inline bool load_rebake_wfc4_file(const fs::path& wfcPath, const dance::Clip& clip,
                                  std::array<dance::SkirtBake, 2>& outTracks) {
    outTracks = {};
    std::ifstream in(wfcPath, std::ios::binary);
    if (!in) return false;
    char magic[4]{};
    if (!in.read(magic, 4) || std::memcmp(magic, "WFC4", 4) != 0) return false;
    in.seekg(0, std::ios::end);
    const auto sz = in.tellg();
    if (sz < 24 || sz > (512ll << 20)) return false;
    std::vector<unsigned char> buf(static_cast<size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) return false;
    const uint64_t calc = wuwa_live_wxr1::fnv1a_update(14695981039346656037ull, buf.data(), buf.size() - 8u);
    uint64_t stored = 0;
    std::memcpy(&stored, buf.data() + buf.size() - 8u, 8u);
    if (calc != stored) return false;

    int32_t ver{}, fileSides{}, fileFrames{};
    std::memcpy(&ver, buf.data() + 4, 4);
    std::memcpy(&fileSides, buf.data() + 8, 4);
    std::memcpy(&fileFrames, buf.data() + 12, 4);
    if (ver != 2 || fileSides != clip.sides() || fileFrames != clip.frames) return false;

    size_t off = 16;
    std::array<dance::SkirtBake, 2> tracks{};
    for (int side = 0; side < fileSides; ++side) {
        if (off + 8 > buf.size() - 8) return false;
        int32_t modelId{}, boneCount{};
        std::memcpy(&modelId, buf.data() + off, 4);
        std::memcpy(&boneCount, buf.data() + off + 4, 4);
        off += 8;
        const int expected = side ? clip.reply : clip.lead;
        if (modelId != expected || boneCount <= 0 || boneCount > 512 || boneCount > clip.parts[side].count)
            return false;
        const size_t idsBytes = size_t(boneCount) * 4u;
        const size_t keyCount = size_t(clip.frames) * size_t(boneCount);
        const size_t keysBytes = keyCount * 28u;
        if (off + idsBytes + keysBytes > buf.size() - 8) return false;

        auto& track = tracks[size_t(side)];
        track.bones.resize(size_t(boneCount));
        std::memcpy(track.bones.data(), buf.data() + off, idsBytes);
        off += idsBytes;
        bool seen[pose::max_bones]{};
        for (int b : track.bones) {
            if (b <= 0 || b >= clip.parts[side].count || seen[b]) return false;
            seen[b] = true;
        }
        track.values.resize(keyCount);
        track.deltas.resize(keyCount);
        for (size_t k = 0; k < keyCount; ++k) {
            float raw[7]{};
            std::memcpy(raw, buf.data() + off + k * 28u, 28u);
            for (float v : raw) if (!std::isfinite(v)) return false;
            const pose::Q q{raw[0], raw[1], raw[2], raw[3]};
            const pose::V3 d{raw[4], raw[5], raw[6]};
            if (!(std::abs(pose::norm2(q) - 1.f) < .001f)) return false;
            if (d.x * d.x + d.y * d.y + d.z * d.z > 5.07f) return false;
            track.values[k] = q;
            track.deltas[k] = d;
        }
        off += keysBytes;
        track.is_wfc4 = true;
        track.bang_mask.assign(size_t(boneCount), 0);

        // Match WuWaLiveFabricCache.inl bang_mask auto-detection from XPA bind geometry
        std::vector<XpaBoneRecord> xb;
        const auto xpaFile = dance::xpbd_root() / L"assets" / (L"model_" + std::to_wstring(expected) + L".xpa");
        if (load_xpa_bones(xpaFile, expected, clip.parts[side].count, xb)) {
            const int bn = clip.parts[side].count;
            if (!dance::matches_fabric_bones(xb, seen)) return false;
            std::vector<float> sp(size_t(bn), 0.f);
            auto vlen = [](const float a[3]) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); };
            for (int j = bn - 1; j >= 0; --j) {
                sp[size_t(j)] = (std::max)(sp[size_t(j)], vlen(xb[size_t(j)].tip));
                const int p = xb[size_t(j)].p;
                if (p >= 0 && p < j && xb[size_t(p)].k == xb[size_t(j)].k) {
                    const float dx[3]{xb[size_t(j)].x[0] - xb[size_t(p)].x[0],
                                      xb[size_t(j)].x[1] - xb[size_t(p)].x[1],
                                      xb[size_t(j)].x[2] - xb[size_t(p)].x[2]};
                    sp[size_t(p)] = (std::max)(sp[size_t(p)], sp[size_t(j)] + vlen(dx));
                }
            }
            for (int j = 0; j < bn; ++j) {
                const int p = xb[size_t(j)].p;
                if (p >= 0 && p < j && xb[size_t(p)].k == xb[size_t(j)].k) sp[size_t(j)] = sp[size_t(p)];
            }
            for (size_t bi = 0; bi < track.bones.size(); ++bi) {
                const int bj = track.bones[bi];
                if (bj < 0 || bj >= bn || xb[size_t(bj)].k != 4 || sp[size_t(bj)] >= 16.f) continue;
                int r = bj;
                while (xb[size_t(r)].p >= 0 && xb[size_t(r)].p < r && xb[size_t(xb[size_t(r)].p)].k == 4)
                    r = xb[size_t(r)].p;
                if (xb[size_t(r)].x[1] > -3.5f) track.bang_mask[bi] = 1;
            }
        }
    }
    if (off + 8 != buf.size()) return false;
    outTracks = std::move(tracks);
    return true;
}

// Safely remove ONLY recalculable rebake caches (`edit_*.wfc` and stray `.tmp`) under `.fabric40xpbd6`.
// Preserves original base `.wfc`, projects-v1.txt, and `edits/*.wle` untouched!
inline size_t clear_album_rebake_caches(const fs::path& fabricDir) {
    size_t removed = 0;
    std::error_code ec;
    if (fabricDir.empty() || !fs::is_directory(fabricDir, ec)) return 0;
    for (const auto& entry : fs::directory_iterator(fabricDir, ec)) {
        if (ec || !entry.is_regular_file(ec)) { ec.clear(); continue; }
        const std::wstring name = entry.path().filename().wstring();
        const std::wstring ext = entry.path().extension().wstring();
        if ((name.rfind(L"edit_", 0) == 0 && ext == L".wfc") || ext == L".tmp") {
            std::error_code rec;
            if (fs::remove(entry.path(), rec) && !rec) ++removed;
        }
    }
    return removed;
}

} // namespace wuwa_live_rebake
