#pragma once
// Unified cloth, silk-wave skirt, sleeve/lapel/ribbon (Bone_Piao), and hair solver.
//   1) Skirt: exact 45.6 KB polar-cross-section limb SDFs + smooth chain fanning + Silk Wave lag
//      + tangential sway + deadzoned/low-passed pelvis acceleration (zero idle ghost-flipping!).
//   2) Bone_Piao (4,592 sleeve/lapel/cape/ribbon bones across 73 models): true damped gravity pendulum
//      with WorldDamping, progressive chain lag, and rest-aware body capsule collision (no cardboard cuffs!).
//   3) Hair: fitted head/neck/chest/back/shoulder/arm capsules with gentle WorldDamping drape.
// Writes local rotations only; never modifies bone positions or scales.
#include "WuWaLiveClothSdf.hpp"
#include "WuWaLiveClothSolver.hpp"
#include "WuWaLivePiaoData.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace wuwa_live_sdf {
using wuwa_live_pose::Q;
using wuwa_live_pose::Transform;
using wuwa_live_pose::V3;
using wuwa_live_pose::cross;
using wuwa_live_pose::dot;
using wuwa_live_pose::inverse;
using wuwa_live_pose::length;
using wuwa_live_pose::product;
using wuwa_live_pose::radians;
using wuwa_live_pose::rotate;
using wuwa_live_pose::unit;

inline bool supported(int model) {
    return model >= 0 && model + 1 < int(std::size(chain_ranges)) &&
           sdf_offset[model] >= 0 && seg_offset[model] >= 0;
}

inline bool piao_supported(int model) {
    return model >= 0 && model + 1 < int(std::size(wuwa_live_piao::piao_ranges)) &&
           wuwa_live_piao::piao_ranges[model] < wuwa_live_piao::piao_ranges[model + 1];
}

// Generic headwear detector across all 74 rigs (hats, crowns, berets, bonnets, bows, hairpins):
// prevents head-mounted rigid accessories from drooping flat under cloth gravity!
inline bool is_rigid_headwear(int model, int bone) {
    if (model < 0 || model >= int(std::size(wuwa_live_pose::detail_rigs))) return false;
    const auto& rig = wuwa_live_pose::detail_rigs[model];
    for (int i = rig.start; i < rig.end; ++i) {
        if (wuwa_live_pose::details[i].index != bone) continue;
        const char* s = wuwa_live_pose::details[i].name;
        if (!s) return false;
        char low[96]{};
        int k = 0;
        for (; s[k] && k < 95; ++k) low[k] = (s[k] >= 'A' && s[k] <= 'Z') ? char(s[k] + 32) : s[k];
        auto has = [&](const char* pat) { return std::strstr(low, pat) != nullptr; };
        return has("maozi") || has("limao") || has("hat") || has("cap") || has("crown") ||
               has("beret") || has("bonnet") || has("toushi") || has("hudiejie");
    }
    return false;
}

struct RuntimeLimbSeg {
    V3 a{}, u{}, v{}, axis{};
    float seg_len{}, inv_len{};
    const unsigned char* grid{};
    int n_slices{};
};

inline int build_limb_segs(RuntimeLimbSeg* dst, const Transform* world, int model) {
    if (!supported(model)) return 0;
    const int base_seg = seg_offset[model];
    const unsigned char* base_grid = sdf_bytes + sdf_offset[model];
    for (int i = 0; i < 6; ++i) {
        const auto& s = limb_segs[base_seg + i];
        V3 pa = world[s.a].position;
        V3 pb = world[s.b].position;
        V3 ab = pb - pa;
        float len = length(ab);
        V3 axis = len > 1e-4f ? (ab * (1.f / len)) : V3{0.f, 0.f, -1.f};
        V3 u_raw = rotate(world[s.a].rotation, V3{s.ux, s.uy, s.uz});
        V3 u = u_raw - axis * dot(u_raw, axis);
        float ul = length(u);
        if (ul < 1e-4f) {
            V3 alt = std::abs(axis.x) > 0.8f ? V3{0.f, 1.f, 0.f} : V3{1.f, 0.f, 0.f};
            u = alt - axis * dot(alt, axis);
            ul = length(u);
        }
        u = u * (1.f / std::max(ul, 1e-5f));
        V3 v = cross(axis, u);
        dst[i] = {pa, u, v, axis, len, len > 1e-4f ? (1.f / len) : 0.f,
                  base_grid + s.slice_offset * kAngBins, s.slice_count};
    }
    return 6;
}

inline float eval_limb_sdf(V3 p, const RuntimeLimbSeg* segs, int seg_count) {
    constexpr float kPi = 3.14159265358979f;
    constexpr float kInv2Pi = 0.5f / kPi;
    float best_sd = 1e9f;
    for (int i = 0; i < seg_count; ++i) {
        const auto& s = segs[i];
        if (s.seg_len < 1.f) continue;
        const V3 rel = p - s.a;
        const float axial = dot(rel, s.axis);
        const float t = axial * s.inv_len;
        if (t < -0.18f || t > 1.18f) continue;
        const float end_pad = t < 0.f ? (-axial) : (t > 1.f ? (axial - s.seg_len) : 0.f);
        const float tc = std::clamp(t, 0.f, 0.9999f);
        const float fs = tc * float(s.n_slices - 1);
        const int s0 = int(fs);
        const int s1 = std::min(s.n_slices - 1, s0 + 1);
        const float ts = fs - float(s0);

        const float rx = dot(rel, s.u);
        const float ry = dot(rel, s.v);
        const float rad = std::hypot(rx, ry);
        const float ang = std::atan2(ry, rx);
        const float fb = (ang + kPi) * kInv2Pi * float(kAngBins);
        int b0 = int(std::floor(fb)) & (kAngBins - 1);
        int b1 = (b0 + 1) & (kAngBins - 1);
        const float tb = fb - std::floor(fb);

        const unsigned char* r0p = s.grid + s0 * kAngBins;
        const unsigned char* r1p = s.grid + s1 * kAngBins;
        const float r0 = float(r0p[b0]) * (1.f - tb) + float(r0p[b1]) * tb;
        const float r1 = float(r1p[b0]) * (1.f - tb) + float(r1p[b1]) * tb;
        const float surf_r = (r0 * (1.f - ts) + r1 * ts) * (16.f / 255.f);

        const float sd = (rad - surf_r) + end_pad * 1.15f;
        if (sd < best_sd) best_sd = sd;
    }
    return best_sd;
}

inline Q q_axis_rad(V3 axis, float rad) {
    if (std::abs(rad) < 1e-6f) return {};
    const float h = 0.5f * rad;
    const float s = std::sin(h);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(h)};
}

inline Q slew_limit_quat(const Q& prev, const Q& target, float max_rad) {
    if (max_rad <= 0.f) return prev;
    float dp = prev.x * target.x + prev.y * target.y + prev.z * target.z + prev.w * target.w;
    Q dst = target;
    if (dp < 0.f) { dp = -dp; dst = {-target.x, -target.y, -target.z, -target.w}; }
    const float ang = 2.f * std::acos(std::clamp(dp, 0.f, 1.f));
    if (ang <= max_rad || ang < 1e-6f) return dst;
    return wuwa_live_pose::unit(wuwa_live_pose::slerp(prev, dst, max_rad / ang));
}

struct LinkState {
    V3 tip_pos{}, tip_vel{}, last_ref{}, previous{};
};

struct ClothState {
    static constexpr int kMaxChains = 64;
    static constexpr int kMaxHair = 384;
    static constexpr int kMaxPiao = 192;
    float root_ang[kMaxChains]{};
    float root_vel[kMaxChains]{};
    float mid_ang[kMaxChains]{};
    float mid_vel[kMaxChains]{};
    float sway_ang[kMaxChains]{};
    float sway_vel[kMaxChains]{};
    float tan_ang[kMaxChains]{};
    float tan_vel[kMaxChains]{};
    float wave_ang[kMaxChains]{};
    float wave_vel[kMaxChains]{};
    float prev_root_req[kMaxChains]{};
    V3 prev_pelvis{};
    V3 prev_pelvis_vel{};
    V3 filt_pelvis_vel{};
    V3 filt_pelvis_acc{};
    Q prev_pelvis_rot{};
    float filt_spin_spd{};
    float acc_dt{};
    LinkState hair[kMaxHair]{};
    LinkState piao[kMaxPiao]{};
    Q hair_sw[kMaxHair]{};
    Q piao_sw[kMaxPiao]{};
    bool initialized{false};
    int model{-1};
    uint64_t session{};
    float prev_time{};

    void clear() {
        std::memset(root_ang, 0, sizeof(root_ang));
        std::memset(root_vel, 0, sizeof(root_vel));
        std::memset(mid_ang, 0, sizeof(mid_ang));
        std::memset(mid_vel, 0, sizeof(mid_vel));
        std::memset(sway_ang, 0, sizeof(sway_ang));
        std::memset(sway_vel, 0, sizeof(sway_vel));
        std::memset(tan_ang, 0, sizeof(tan_ang));
        std::memset(tan_vel, 0, sizeof(tan_vel));
        std::memset(wave_ang, 0, sizeof(wave_ang));
        std::memset(wave_vel, 0, sizeof(wave_vel));
        std::memset(prev_root_req, 0, sizeof(prev_root_req));
        std::memset(hair, 0, sizeof(hair));
        std::memset(piao, 0, sizeof(piao));
        for (int i = 0; i < kMaxHair; ++i) hair_sw[i] = {};
        for (int i = 0; i < kMaxPiao; ++i) piao_sw[i] = {};
        prev_pelvis = prev_pelvis_vel = filt_pelvis_vel = filt_pelvis_acc = {};
        prev_pelvis_rot = {};
        filt_spin_spd = 0.f;
        acc_dt = 0.f;
        initialized = false;
        model = -1;
        session = 0;
        prev_time = 0.f;
    }
};

struct Config {
    const bool* driven{};
    const Q* corrections{};
    float margin_skirt{0.75f};
    float partner_margin{0.85f};
    float max_root_deg{96.f};
    float max_mid_deg{64.f};
    float release_omega{10.5f};   // clean silk release (mmd-06 proven baseline)
    float release_zeta{0.76f};    // near-critical damping (kills repeated flap/bounce on long skirts!)
    float sway_gain{0.95f};
    float wave_gain{1.0f};
    float blend_weight{1.f};
    bool enable_hair{true};
    bool enable_piao{true};
    bool enable_seams{true};
    bool reset{false};
};

// Solve skirt (SDF + Silk Wave + deadzoned sway), Bone_Piao (sleeves/lapels/ribbons), and hair.
// Use the longest path, not the sum of sibling branches, to identify long locks and trains.
inline void long_chain(const auto* nodes, int count, float* span) {
    for (int i = count - 1; i >= 0; --i) {
        span[i] += nodes[i].length;
        int parent = nodes[i].parent_node;
        if (parent >= 0) span[parent] = std::max(span[parent], span[i]);
    }
    for (int i = 0; i < count; ++i) {
        int parent = nodes[i].parent_node;
        span[i] = parent >= 0 ? span[parent] : std::clamp((span[i] - 20.f) / 15.f, 0.f, 1.f);
    }
}
inline void solve(
    Transform* local,
    Transform* world_base,
    int model,
    int bone_count,
    const short* parents,
    int pelvis_bone,
    int head_bone,
    ClothState& state,
    float elapsed,
    const Config& cfg,
    const RuntimeLimbSeg* partner_segs = nullptr,
    int partner_seg_count = 0,
    const wuwa_live_cloth::TaperedCapsule* partner_body_caps = nullptr,
    int partner_body_cap_count = 0) {
    if (!supported(model) || bone_count <= 0 || bone_count > 512) return;
    const float blend = std::clamp(cfg.blend_weight, 0.f, 1.f);
    if (blend <= 0.f) return;

    const V3 pelvis_pos = (pelvis_bone >= 0 && pelvis_bone < bone_count) ? world_base[pelvis_bone].position : V3{};
    const Q pelvis_rot = (pelvis_bone >= 0 && pelvis_bone < bone_count) ? world_base[pelvis_bone].rotation : Q{};
    const bool teleport = cfg.reset || !state.initialized || state.model != model ||
                          elapsed < 0.f || elapsed > 0.25f ||
                          length(pelvis_pos - state.prev_pelvis) > 85.f;

    // Accumulate ultra-short callback intervals (< 8ms) so we NEVER divide by 1ms jitter and explode acceleration!
    float dt = 0.f;
    bool step_physics = false;
    if (teleport) {
        dt = 0.f;
        step_physics = false;
        state.acc_dt = 0.f;
        state.prev_pelvis = pelvis_pos;
        state.prev_pelvis_vel = state.filt_pelvis_vel = state.filt_pelvis_acc = {};
        state.prev_pelvis_rot = pelvis_rot;
        state.filt_spin_spd = 0.f;
    } else {
        state.acc_dt = std::min(state.acc_dt + elapsed, 0.08f);
        if (state.acc_dt >= 0.008f) {
            dt = state.acc_dt;
            state.acc_dt = 0.f;
            step_physics = true;
        }
    }

    RuntimeLimbSeg own_segs[6];
    const int own_cnt = build_limb_segs(own_segs, world_base, model);

    int p_cnt = partner_seg_count;
    if (partner_segs && p_cnt > 0) {
        V3 pd = pelvis_pos - partner_segs[0].a;
        if (dot(pd, pd) > 130.f * 130.f) p_cnt = 0;
    }

    // Body contact takes precedence over arm and cloth grazing.
    const bool paired = partner_body_caps && partner_body_cap_count > 0 &&
        length(pelvis_pos - partner_body_caps[0].a) < 135.f;
    auto peerContact = [&](V3 p, float margin, bool panel=false) {
        V3 push{};
        float deepest = 0.f;
        for (int i=0; i<partner_body_cap_count; ++i) {
            const auto& cap = partner_body_caps[i];
            if (cap.region == 4) continue;
            V3 d = p - cap.a;
            float t = std::clamp(dot(d,cap.ab)*cap.inv_l2,0.f,1.f);
            d = d - cap.ab*t;
            float r = cap.ra + t*(cap.rb-cap.ra) + margin;
            if (dot(d,d) >= r*r) continue;
            float dist = length(d);
            if (r-dist > deepest && dist > .0001f) {
                deepest = r-dist;
                push = d*(deepest/dist);
                if (panel && cap.region==5) push=push*.18f;
            }
        }
        return push;
    };

    const int c0 = chain_ranges[model], c1 = chain_ranges[model + 1];
    const int c_count = std::min(c1 - c0, ClothState::kMaxChains);
    const int s0 = seam_ranges[model], s1 = seam_ranges[model + 1];

    // Low-passed, deadzoned pelvis acceleration — COMPLETELY kills idle breathing / jitter ghost-flipping!
    if (step_physics) {
        const V3 dp = pelvis_pos - state.prev_pelvis;
        V3 raw_v = (length(dp) < 0.12f) ? V3{} : (dp * (1.f / dt));
        float rvl = length(raw_v);
        if (rvl > 320.f) raw_v = raw_v * (320.f / rvl);
        const float alpha_v = 1.f - std::exp(-dt / 0.06f);
        state.filt_pelvis_vel = state.filt_pelvis_vel + (raw_v - state.filt_pelvis_vel) * alpha_v;
        V3 raw_a = (state.filt_pelvis_vel - state.prev_pelvis_vel) * (1.f / dt);
        state.prev_pelvis_vel = state.filt_pelvis_vel;
        const float ral = length(raw_a);
        if (ral > 1400.f) raw_a = raw_a * (1400.f / ral);
        const float alpha_a = 1.f - std::exp(-dt / 0.09f);
        state.filt_pelvis_acc = state.filt_pelvis_acc + (raw_a - state.filt_pelvis_acc) * alpha_a;
        state.prev_pelvis = pelvis_pos;
        const Q dq = unit(pelvis_rot * inverse(state.prev_pelvis_rot));
        const float raw_spin = std::min(2.f * std::atan2(std::abs(dq.z), std::abs(dq.w)) / dt, 10.f);
        const float alpha_sp = 1.f - std::exp(-dt / 0.08f);
        state.filt_spin_spd = state.filt_spin_spd + (raw_spin - state.filt_spin_spd) * alpha_sp;
        state.prev_pelvis_rot = pelvis_rot;
    }

    // Apply deadzone to filtered acceleration & yaw spin (strictly above idle breathing, responsive on dance motion!).
    V3 eff_acc = state.filt_pelvis_acc;
    const float acc_mag = length(eff_acc);
    if (acc_mag < 95.f) eff_acc = {};
    else eff_acc = eff_acc * ((acc_mag - 95.f) / acc_mag);
    const float eff_spin = (state.filt_spin_spd > 0.38f) ? (state.filt_spin_spd - 0.38f) : 0.f;

    static thread_local float req_root[ClothState::kMaxChains];
    static thread_local float req_mid[ClothState::kMaxChains];
    static thread_local float root_pen[ClothState::kMaxChains];
    static thread_local float mid_pen[ClothState::kMaxChains];
    static thread_local V3 lift_axes[ClothState::kMaxChains];
    static thread_local V3 out_dirs[ClothState::kMaxChains];
    static thread_local V3 tan_axes[ClothState::kMaxChains];
    static thread_local int mid_splits[ClothState::kMaxChains];
    static thread_local Q chain_root_q[ClothState::kMaxChains];
    static thread_local Q chain_mid_q[ClothState::kMaxChains];

    auto chain_min_clearance = [&](int bi0, int bi1, int pivot_b, V3 axis, float rad,
                                   const Q& parent_delta, int parent_pivot) -> float {
        const Q q_lift = q_axis_rad(axis, rad);
        const Q q_tot = unit(q_lift * parent_delta);
        const V3 anc0 = world_base[pivot_b].position + (parent_pivot >= 0
            ? (rotate(parent_delta, world_base[pivot_b].position - world_base[parent_pivot].position) -
               (world_base[pivot_b].position - world_base[parent_pivot].position))
            : V3{});
        float worst = 1e9f;
        for (int bi = bi0; bi < bi1; ++bi) {
            const auto& sb = skirt_cbones[bi];
            if (sb.vert_end <= sb.vert_start) continue;
            const V3 rel_b = rotate(parent_delta, world_base[sb.bone].position - world_base[pivot_b].position);
            const V3 bw_pos = anc0 + rotate(q_lift, rel_b);
            const Q bw_rot = unit(q_tot * world_base[sb.bone].rotation);
            const V3 bw_scl = world_base[sb.bone].scale;
            for (int vi = sb.vert_start; vi < sb.vert_end; ++vi) {
                const auto& sv = skirt_sverts[vi];
                const V3 p = bw_pos + rotate(bw_rot, product(bw_scl, V3{sv.lx, sv.ly, sv.lz}));
                // Guarantee 0.000 deg rest lift & +-0.35 cm breathing immunity regardless of cfg.margin_skirt!
                const float eff_margin = std::min(cfg.margin_skirt, sv.rest_allow);
                float sd = eval_limb_sdf(p, own_segs, own_cnt) - eff_margin;
                if (sd < worst) worst = sd;
                // In a duet leave partner legs to the soft panel constraint.
                // The lift search is reserved for the wearer's own legs.
                if (p_cnt > 0 && !paired) {
                    float sp = eval_limb_sdf(p, partner_segs, p_cnt) - cfg.partner_margin;
                    if (sp < worst) worst = sp;
                }
            }
        }
        return worst;
    };

    const float max_root_r = cfg.max_root_deg * radians;
    const float max_mid_r = cfg.max_mid_deg * radians;

    // 1) Minimal collision-free lift angle for every skirt chain
    for (int ci = 0; ci < c_count; ++ci) {
        const auto& ch = skirt_chains[c0 + ci];
        lift_axes[ci] = unit(rotate(pelvis_rot, V3{ch.lx, ch.ly, ch.lz}));
        out_dirs[ci] = unit(rotate(pelvis_rot, V3{ch.ox, ch.oy, ch.oz}));
        tan_axes[ci] = out_dirs[ci]; // rotating around outward radial axis swings the skirt sideways like a fan!
        const int n_b = ch.bone_end - ch.bone_start;
        const int root_b = skirt_cbones[ch.bone_start].bone;

        Q p_delta{};
        int p_piv = -1;
        if (ch.parent_chain >= 0 && ch.parent_chain < ci) {
            const int pci = ch.parent_chain;
            p_delta = unit(chain_mid_q[pci] * chain_root_q[pci]);
            p_piv = skirt_cbones[skirt_chains[c0 + pci].bone_start].bone;
        }

        const int split = (n_b >= 4) ? (ch.bone_start + std::max(2, n_b / 2)) : ch.bone_end;
        const int root_check_end = (split < ch.bone_end) ? (split + 1) : ch.bone_end;
        mid_splits[ci] = split;

        // Root MUST cover the split bone itself so a thigh vertex at mid_b uses the full hip-to-thigh
        // lever arm (~1-2 deg) instead of spinning mid_b around its own origin by 25-29 deg!
        float c0_root = chain_min_clearance(ch.bone_start, root_check_end, root_b, lift_axes[ci], 0.f, p_delta, p_piv);
        root_pen[ci] = (c0_root < 0.f) ? (-c0_root) : 0.f;
        float ang_r = 0.f;
        if (c0_root < 0.f) {
            float lo = 0.f, hi = max_root_r;
            float best_a = 0.f, best_c = c0_root;
            bool found = false;
            constexpr int scan_steps = 16;
            for (int k = 1; k <= scan_steps; ++k) {
                float a = max_root_r * (float(k) / float(scan_steps));
                float cl = chain_min_clearance(ch.bone_start, root_check_end, root_b, lift_axes[ci], a, p_delta, p_piv);
                if (cl > best_c) { best_c = cl; best_a = a; }
                if (cl >= 0.f) {
                    lo = max_root_r * (float(k - 1) / float(scan_steps));
                    hi = a;
                    found = true;
                    break;
                }
            }
            if (found) {
                for (int it = 0; it < 6; ++it) {
                    float mid = 0.5f * (lo + hi);
                    if (chain_min_clearance(ch.bone_start, root_check_end, root_b, lift_axes[ci], mid, p_delta, p_piv) >= 0.f)
                        hi = mid;
                    else
                        lo = mid;
                }
                ang_r = hi;
            } else {
                ang_r = best_a;
            }
        }
        req_root[ci] = paired ? ang_r * .85f : ang_r;

        float ang_m = 0.f;
        float mpen = 0.f;
        if (split + 1 < ch.bone_end) {
            const Q root_plus_p = unit(q_axis_rad(lift_axes[ci], ang_r) * p_delta);
            const int mid_b = skirt_cbones[split].bone;
            float c0_mid = chain_min_clearance(split + 1, ch.bone_end, mid_b, lift_axes[ci], 0.f, root_plus_p, root_b);
            if (c0_mid < 0.f) {
                mpen = -c0_mid;
                float lo = 0.f, hi = max_mid_r;
                float best_a = 0.f, best_c = c0_mid;
                bool found = false;
                constexpr int scan_steps = 10;
                for (int k = 1; k <= scan_steps; ++k) {
                    float a = max_mid_r * (float(k) / float(scan_steps));
                    float cl = chain_min_clearance(split + 1, ch.bone_end, mid_b, lift_axes[ci], a, root_plus_p, root_b);
                    if (cl > best_c) { best_c = cl; best_a = a; }
                    if (cl >= 0.f) {
                        lo = max_mid_r * (float(k - 1) / float(scan_steps));
                        hi = a;
                        found = true;
                        break;
                    }
                }
                if (found) {
                    for (int it = 0; it < 5; ++it) {
                        float mid = 0.5f * (lo + hi);
                        if (chain_min_clearance(split + 1, ch.bone_end, mid_b, lift_axes[ci], mid, root_plus_p, root_b) >= 0.f)
                            hi = mid;
                        else
                            lo = mid;
                    }
                    ang_m = hi;
                } else {
                    ang_m = best_a;
                }
            }
        }
        mid_pen[ci] = mpen;
        req_mid[ci] = ang_m;
        chain_root_q[ci] = q_axis_rad(lift_axes[ci], ang_r);
        chain_mid_q[ci] = q_axis_rad(lift_axes[ci], ang_m);
    }

    // 2) Horizontal seam fanning (upward-only)
    if (cfg.enable_seams) {
        for (int pass = 0; pass < 2; ++pass) {
            for (int si = s0; si < s1; ++si) {
                const auto& sm = chain_seams[si];
                if (sm.a < 0 || sm.b < 0 || sm.a >= c_count || sm.b >= c_count) continue;
                const float r_a = req_root[sm.a], r_b = req_root[sm.b];
                if (r_a > r_b) {
                    req_root[sm.b] = std::max(r_b, r_a * sm.weight);
                    root_pen[sm.b] = std::max(root_pen[sm.b], root_pen[sm.a] * sm.weight);
                } else if (r_b > r_a) {
                    req_root[sm.a] = std::max(r_a, r_b * sm.weight);
                    root_pen[sm.a] = std::max(root_pen[sm.a], root_pen[sm.b] * sm.weight);
                }
                const float m_a = req_mid[sm.a], m_b = req_mid[sm.b];
                if (m_a > m_b) {
                    req_mid[sm.b] = std::max(m_b, m_a * sm.weight * 0.85f);
                    mid_pen[sm.b] = std::max(mid_pen[sm.b], mid_pen[sm.a] * sm.weight * 0.85f);
                } else if (m_b > m_a) {
                    req_mid[sm.a] = std::max(m_a, m_b * sm.weight * 0.85f);
                    mid_pen[sm.a] = std::max(mid_pen[sm.a], mid_pen[sm.b] * sm.weight * 0.85f);
                }
            }
        }
    }

    // 2.5) Generic inner-to-outer skirt layer separation (zero-hardcode!).
    // Ensures an outer skirt panel NEVER lets an inner lining poke through (one-way outward push ONLY).
    static thread_local float ch_rad[ClothState::kMaxChains];
    static thread_local float ch_zbot[ClothState::kMaxChains];
    static thread_local float ch_ztop[ClothState::kMaxChains];
    static thread_local int ch_order[ClothState::kMaxChains];
    auto chain_radial_stats = [&](int ci, float r_ang, float z_lo, float z_hi, float& out_max_r, float& out_avg_r, float& out_zb, float& out_zt) {
        const auto& ch = skirt_chains[c0 + ci];
        const int root_b = skirt_cbones[ch.bone_start].bone;
        const Q q_lift = q_axis_rad(lift_axes[ci], r_ang);
        const V3 anc0 = world_base[root_b].position;
        out_max_r = 0.f; out_avg_r = 0.f; out_zb = 1e9f; out_zt = -1e9f;
        int cnt_v = 0;
        for (int bi = ch.bone_start; bi < ch.bone_end; ++bi) {
            const auto& sb = skirt_cbones[bi];
            if (sb.vert_end <= sb.vert_start) continue;
            const V3 bw_pos = anc0 + rotate(q_lift, world_base[sb.bone].position - anc0);
            const Q bw_rot = unit(q_lift * world_base[sb.bone].rotation);
            const V3 bw_scl = world_base[sb.bone].scale;
            for (int vi = sb.vert_start; vi < sb.vert_end; ++vi) {
                const auto& sv = skirt_sverts[vi];
                const V3 p = bw_pos + rotate(bw_rot, product(bw_scl, V3{sv.lx, sv.ly, sv.lz}));
                out_zb = std::min(out_zb, p.z);
                out_zt = std::max(out_zt, p.z);
                if (p.z < z_lo || p.z > z_hi) continue;
                const float r = std::hypot(p.x - pelvis_pos.x, p.y - pelvis_pos.y);
                out_max_r = std::max(out_max_r, r);
                out_avg_r += r;
                ++cnt_v;
            }
        }
        if (cnt_v > 0) out_avg_r /= float(cnt_v);
    };
    for (int ci = 0; ci < c_count; ++ci) {
        float mr = 0.f;
        chain_radial_stats(ci, 0.f, -1e9f, 1e9f, mr, ch_rad[ci], ch_zbot[ci], ch_ztop[ci]);
        ch_order[ci] = ci;
    }
    std::sort(ch_order, ch_order + c_count, [&](int a, int b) { return ch_rad[a] < ch_rad[b]; });

    auto enforce_layer_order = [&](float* r_arr, float* m_arr) {
        for (int oi = 1; oi < c_count; ++oi) {
            const int outer = ch_order[oi];
            for (int ii = 0; ii < oi; ++ii) {
                const int inner = ch_order[ii];
                if (ch_rad[outer] <= ch_rad[inner] + 0.5f) continue;
                if (dot(out_dirs[inner], out_dirs[outer]) <= 0.85f) continue; // true overlapping layer (<32 deg)
                const float zlo = std::max(ch_zbot[inner], ch_zbot[outer]);
                const float zhi = std::min(ch_ztop[inner], ch_ztop[outer]);
                if (zhi <= zlo + 2.0f) continue;
                // Parallel-hinge one-way angular coupling: outer skirt ALWAYS clears at least as far as its inner lining!
                // Zero radial mismatch, zero rest inflation, guaranteed NEVER to explode to 96 deg or let inner poke through.
                if (r_arr[outer] < r_arr[inner]) r_arr[outer] = r_arr[inner];
                if (m_arr && m_arr[outer] < m_arr[inner]) m_arr[outer] = m_arr[inner];
            }
        }
    };
    enforce_layer_order(req_root, req_mid);

    // 3) Silk-soft temporal release + wave lag + tangential fanning (with zero idle ghost-flipping!).
    for (int ci = 0; ci < c_count; ++ci) {
        if (teleport) {
            state.root_ang[ci] = req_root[ci]; state.root_vel[ci] = 0.f;
            state.mid_ang[ci] = req_mid[ci]; state.mid_vel[ci] = 0.f;
            state.sway_ang[ci] = 0.f; state.sway_vel[ci] = 0.f;
            state.tan_ang[ci] = 0.f; state.tan_vel[ci] = 0.f;
            state.wave_ang[ci] = 0.f; state.wave_vel[ci] = 0.f;
            state.prev_root_req[ci] = req_root[ci];
        } else if (step_physics) {
            auto step_one = [&](float& val, float& vel, float req, float omega, float zeta, float pen_cm) {
                if (req >= val) {
                    // C1 penetration-scaled attack: gentle glide on shallow grazes (no small bumps!),
                    // ramping smoothly up to brisk 14 rad/s clearance on deep real kicks!
                    const float deep = wuwa_live_pose::smooth_weight((pen_cm - 0.28f) / 1.10f);
                    const float max_rate = 1.6f + 9.8f * deep;
                    const float max_jump = max_rate * dt;
                    const float next = (req - val > max_jump) ? (val + max_jump) : req;
                    const float new_v = std::clamp((next - val) / dt, 0.f, 2.6f);
                    val = next;
                    vel = std::max(vel, new_v * 0.22f);
                } else {
                    const float acc = (req - val) * (omega * omega) - 2.f * zeta * omega * vel
                                    - (paired ? 32.f * std::sin(val-req) + 2.f * vel : 0.f);
                    vel += acc * dt;
                    val += vel * dt;
                    if (val < req) { val = req; vel = 0.f; }
                }
            };
            const float prev_r = state.root_ang[ci];
            step_one(state.root_ang[ci], state.root_vel[ci], req_root[ci], cfg.release_omega, cfg.release_zeta, root_pen[ci]);
            step_one(state.mid_ang[ci], state.mid_vel[ci], req_mid[ci], cfg.release_omega * 0.72f, cfg.release_zeta * 0.72f, mid_pen[ci]);

            // Real outward inertia + centrifugal spin flare ONLY past deadzones (zero idle flip, zero inward clip!).
            if (cfg.sway_gain > 0.f) {
                const float spin_flare = std::clamp(eff_spin * 0.088f, 0.f, 0.30f);
                const float drive = std::clamp((-dot(eff_acc, out_dirs[ci]) * 0.00068f + spin_flare) * cfg.sway_gain, 0.f, 0.44f);
                const float w_s = 5.8f, z_s = 0.42f;
                const float a_s = (drive - state.sway_ang[ci]) * (w_s * w_s) - 2.f * z_s * w_s * state.sway_vel[ci]
                    - (paired ? 25.f * std::sin(state.sway_ang[ci]) + 4.f * state.sway_vel[ci] : 0.f);
                state.sway_vel[ci] += a_s * dt;
                state.sway_ang[ci] = std::clamp(state.sway_ang[ci] + state.sway_vel[ci] * dt, 0.f, 0.46f);

                // Tangential sideways fan-sway (silky side-to-side flutter during turns/steps!)
                const V3 side_dir = cross(V3{0.f, 0.f, 1.f}, out_dirs[ci]);
                const float t_drive = std::clamp(-dot(eff_acc, side_dir) * 0.00064f * cfg.sway_gain, -0.34f, 0.34f);
                const float w_t = 5.4f, z_t = 0.44f;
                const float a_t = (t_drive - state.tan_ang[ci]) * (w_t * w_t) - 2.f * z_t * w_t * state.tan_vel[ci];
                state.tan_vel[ci] += a_t * dt;
                state.tan_ang[ci] = std::clamp(state.tan_ang[ci] + state.tan_vel[ci] * dt, -0.36f, 0.36f);
            }

            // Silk Wave secondary S-curve ripple driven by smoothed actual lift rate,
            // gated on real active lifts (> 2 deg) and deadzoned below 0.38 rad/s (ZERO phantom idle bumps!).
            if (cfg.wave_gain > 0.f) {
                const float raw_dl = std::clamp((state.root_ang[ci] - prev_r) / dt, -5.0f, 5.0f);
                const float gate = wuwa_live_pose::smooth_weight((state.root_ang[ci] - 0.032f) / 0.045f);
                const float dl_mag = std::abs(raw_dl);
                const float dl_dz = (dl_mag > 0.38f) ? (raw_dl * ((dl_mag - 0.38f) / dl_mag)) : 0.f;
                const float w_drive = std::clamp(dl_dz * 0.090f * cfg.wave_gain * gate, -0.14f, 0.34f);
                const float w_w = 5.8f, z_w = 0.50f;
                const float a_w = (w_drive - state.wave_ang[ci]) * (w_w * w_w) - 2.f * z_w * w_w * state.wave_vel[ci];
                state.wave_vel[ci] += a_w * dt;
                state.wave_ang[ci] = std::clamp(state.wave_ang[ci] + state.wave_vel[ci] * dt, -0.10f, 0.34f);
            }
            state.prev_root_req[ci] = state.root_ang[ci];
        }
    }
    // Enforce one-way inner-to-outer layer ordering AFTER release damping too,
    // so an outer skirt can NEVER fall faster than its inner lining and clip!
    if (step_physics) enforce_layer_order(state.root_ang, state.mid_ang);

    // 4) Apply skirt lifts as smooth multi-segment Silk Wave arcs (never rigid planks pivoted at hip!)
    static thread_local Q bone_extra[512];
    static thread_local bool bone_touched[512];
    std::fill_n(bone_touched, bone_count, false);
    for (int i = 0; i < bone_count; ++i) bone_extra[i] = {};

    for (int ci = 0; ci < c_count; ++ci) {
        const auto& ch = skirt_chains[c0 + ci];
        const int n_b = ch.bone_end - ch.bone_start;
        const float sway_b = state.sway_ang[ci] * blend;
        const float tot_r = (state.root_ang[ci] * blend) + sway_b * 0.14f;
        const float tot_m = (state.mid_ang[ci] * blend) + sway_b * 0.32f;
        const float sway_hem = (n_b >= 2) ? (sway_b * 0.54f) : 0.f;
        const float tan_a = state.tan_ang[ci] * blend;
        const float wav_a = state.wave_ang[ci] * blend;
        const int split = mid_splits[ci];

        if (tot_r > 1e-4f || std::abs(tan_a) > 1e-4f) {
            const int b0 = skirt_cbones[ch.bone_start].bone;
            // C1 curved distribution across root + bone 1 + bone 2 (keeps natural soft silk arc even on deep lifts!)
            const float w_hi = wuwa_live_pose::smooth_weight((tot_r - 0.30f) / 0.45f);
            const float f1 = (n_b >= 3) ? (0.22f * (1.f - 0.35f * w_hi)) : ((n_b >= 2) ? (0.14f * (1.f - 0.40f * w_hi)) : 0.f);
            const float f2 = (n_b >= 4) ? (0.08f * (1.f - 0.40f * w_hi)) : 0.f;
            bone_extra[b0] = unit(q_axis_rad(tan_axes[ci], tan_a * 0.25f) * q_axis_rad(lift_axes[ci], tot_r * (1.f - f1 - f2)));
            bone_touched[b0] = true;
            if (f1 > 1e-4f) {
                const int b1 = skirt_cbones[ch.bone_start + 1].bone;
                bone_extra[b1] = unit(q_axis_rad(tan_axes[ci], tan_a * 0.35f) * q_axis_rad(lift_axes[ci], tot_r * f1));
                bone_touched[b1] = true;
            }
            if (f2 > 1e-4f) {
                const int b2 = skirt_cbones[ch.bone_start + 2].bone;
                bone_extra[b2] = unit(q_axis_rad(lift_axes[ci], tot_r * f2));
                bone_touched[b2] = true;
            }
        }
        // Lower hem: combine mid clearance + silky S-curve wave + outward trailing flutter!
        if (tot_m > 1e-4f && split < ch.bone_end) {
            const int bm = skirt_cbones[split].bone;
            bone_extra[bm] = unit(q_axis_rad(lift_axes[ci], tot_m * 0.72f) * bone_extra[bm]);
            bone_touched[bm] = true;
            if (split + 1 < ch.bone_end) {
                const int bm1 = skirt_cbones[split + 1].bone;
                bone_extra[bm1] = unit(q_axis_rad(lift_axes[ci], tot_m * 0.28f) * bone_extra[bm1]);
                bone_touched[bm1] = true;
            }
        }
        // Distribute progressive outward bell flare, S-wave and side flutter toward the bottom hem!
        if ((sway_hem > 1e-4f || std::abs(wav_a) > 1e-4f || std::abs(tan_a) > 1e-4f) && n_b >= 2) {
            float w_sum = 0.f;
            for (int k = 1; k < n_b; ++k) w_sum += float(k);
            const float inv_w = w_sum > 0.f ? (1.f / w_sum) : 0.f;
            for (int k = 1; k < n_b; ++k) {
                const float df = float(k) / float(n_b - 1);
                const float bell = sway_hem * (float(k) * inv_w);
                // Outward-biased Silk Wave: gentle outward flutter & minimal inward fold (never pushes hem into legs/lining!)
                const float curl = bell + ((wav_a >= 0.f) ? (wav_a * 0.72f * df) : (wav_a * 0.12f * df));
                const float side = tan_a * (0.90f * df / float(n_b - 1));
                const int bk = skirt_cbones[ch.bone_start + k].bone;
                const Q q_rip = unit(q_axis_rad(tan_axes[ci], side) * q_axis_rad(lift_axes[ci], curl));
                bone_extra[bk] = unit(q_rip * bone_extra[bk]);
                bone_touched[bk] = true;
            }
        }
        // Solve contact on all skirt links before committing their rotations.
        // Fixed waist, a single pose for both contacts and length-preserving FK.
        if (paired && !cfg.driven && step_physics) {
            static thread_local Transform trial[512];
            static thread_local V3 delta[512];
            static thread_local float load[512];
            float roomLeft=10.f;
            const int start=ch.bone_start;
            for(int iteration=0;iteration<8;++iteration) {
                for(int i=start;i<ch.bone_end;++i){
                    int b=skirt_cbones[i].bone;
                    const auto& parent=i==start?world_base[parents[b]]:trial[parents[b]];
                    auto& joint=trial[b];
                    joint.position=parent.position+rotate(parent.rotation,product(parent.scale,local[b].position));
                    joint.rotation=unit(bone_extra[b]*parent.rotation*local[b].rotation);
                    joint.scale=world_base[b].scale;
                    delta[b]={};
                    load[b]=0.f;
                }
                for(int i=start;i<ch.bone_end;++i){
                    const auto& sb=skirt_cbones[i];
                    auto& joint=trial[sb.bone];
                    for(int vi=sb.vert_start;vi<sb.vert_end;++vi){
                        const auto& v=skirt_sverts[vi];
                        V3 sample=joint.position+rotate(joint.rotation,product(joint.scale,V3{v.lx,v.ly,v.lz}));
                        V3 push=peerContact(sample,5.5f,true);
                        float own=eval_limb_sdf(sample,own_segs,own_cnt);
                        float room=std::min(.65f,v.rest_allow);
                        roomLeft=std::min(roomLeft,own);
                        if(own<room)push=push+out_dirs[ci]*((room-own)*2.f);
                        float depth=length(push);
                        if(depth<.001f)continue;
                        const V3 normal=push*(1.f/depth);
                        float sum=32.f;
                        for(int j=start;j<=i;++j){
                            const auto arm=sample-trial[skirt_cbones[j].bone].position;
                            V3 grad=cross(arm,normal);
                            sum+=dot(grad,grad);
                        }
                        for(int j=start;j<=i;++j){
                            int b=skirt_cbones[j].bone;
                            const auto arm=sample-trial[b].position;
                            const float w=std::min(depth,6.f);
                            delta[b]=delta[b]+cross(arm,push)*(w/sum);
                            load[b]+=w;
                        }
                    }
                }
                for(int i=start;i<ch.bone_end;++i){
                    int b=skirt_cbones[i].bone;
                    V3 change=delta[b]*(.65f*blend/(load[b]+2.f));
                    const V3 outward=lift_axes[ci];
                    change=change-outward*(std::min(0.f,dot(outward,change))*(1.f-wuwa_live_pose::smooth_weight((roomLeft-1.5f)/6.f)));
                    float angle=length(change);
                    if(angle<1.e-6f)continue;
                    bone_extra[b]=unit(q_axis_rad(change*(1.f/angle),angle)*bone_extra[b]);
                    bone_touched[b]=true;
                }
            }
        }
    }

    // Recompute solved skirt world transforms & write local rotations ONLY!
    static thread_local Transform solved[512];
    solved[0] = world_base[0];
    for (int k = 1; k < bone_count; ++k) {
        const int p = parents[k];
        const auto& pw = solved[p];
        solved[k].position = pw.position + rotate(pw.rotation, product(pw.scale, local[k].position));
        solved[k].rotation = unit(pw.rotation * local[k].rotation);
        solved[k].scale = world_base[k].scale;
        // Resolve the skirt before building the envelope for outer ribbons.
        if (cfg.driven && cfg.driven[k]) {
            local[k].rotation = unit(local[k].rotation * wuwa_live_pose::slerp(Q{},cfg.corrections[k],blend));
            solved[k].rotation = unit(pw.rotation * local[k].rotation);
        } else if (bone_touched[k]) {
            solved[k].rotation = unit(bone_extra[k] * solved[k].rotation);
            local[k].rotation = unit(inverse(pw.rotation) * solved[k].rotation);
        }
    }

    // Build body capsules once if Hair or Bone_Piao needs collision!
    // Build live + rest radial skirt envelope (16 azimuth x 6 height bins) so outer Bone_Piao sashes/overskirts
    // NEVER clip inward through pushed skirt layers or inner linings!
    constexpr int kEnvAng = 16, kEnvZ = 6;
    static thread_local float rest_env[kEnvAng][kEnvZ];
    static thread_local float live_env[kEnvAng][kEnvZ];
    auto build_skirt_env = [&](const Transform* pose_w, float out_env[kEnvAng][kEnvZ]) {
        std::memset(out_env, 0, sizeof(float) * kEnvAng * kEnvZ);
        const V3 ref_pel = (pelvis_bone >= 0 && pelvis_bone < bone_count) ? pose_w[pelvis_bone].position : pelvis_pos;
        for (int ci = 0; ci < c_count; ++ci) {
            const auto& ch = skirt_chains[c0 + ci];
            for (int bi = ch.bone_start; bi < ch.bone_end; ++bi) {
                const auto& sb = skirt_cbones[bi];
                const auto& bw = pose_w[sb.bone];
                for (int vi = sb.vert_start; vi < sb.vert_end; ++vi) {
                    const auto& sv = skirt_sverts[vi];
                    const V3 p = bw.position + rotate(bw.rotation, product(bw.scale, V3{sv.lx, sv.ly, sv.lz}));
                    const float dz = p.z - ref_pel.z;
                    if (dz < -70.f || dz > 14.f) continue;
                    const int zb = std::clamp(int((dz + 70.f) / 14.f), 0, kEnvZ - 1);
                    const float dx = p.x - ref_pel.x, dy = p.y - ref_pel.y;
                    const float r = std::hypot(dx, dy);
                    if (r < 1.f) continue;
                    float a = std::atan2(dy, dx);
                    if (a < 0.f) a += 6.2831853f;
                    const int ab = int(a * (float(kEnvAng) / 6.2831853f)) % kEnvAng;
                    if (r > out_env[ab][zb]) out_env[ab][zb] = r;
                }
            }
        }
    };
    const bool run_hair = cfg.enable_hair && wuwa_live_cloth::fitted_supported(model);
    const bool run_piao = cfg.enable_piao && piao_supported(model);
    if (run_piao && c_count > 0) {
        build_skirt_env(world_base, rest_env);
        build_skirt_env(solved, live_env);
    }
    wuwa_live_cloth::TaperedCapsule body_caps[wuwa_live_cloth::kFittedCapsulesPerModel];
    int body_cap_cnt = 0;
    V3 torso_down{0.f, 0.f, -1.f};
    const Q head_rot = (head_bone >= 0 && head_bone < bone_count) ? solved[head_bone].rotation : pelvis_rot;
    if ((run_hair || run_piao) && wuwa_live_cloth::fitted_supported(model)) {
        body_cap_cnt = wuwa_live_cloth::build_capsules(body_caps, solved, model, 0.f);
        if (pelvis_bone >= 0 && head_bone >= 0 && pelvis_bone < bone_count && head_bone < bone_count) {
            torso_down = unit(solved[pelvis_bone].position - solved[head_bone].position);
        }
    }

    const V3 gravity{0.f, 0.f, -980.f};

    // The skirt is the obstacle. Never write back to its solved bones.
    auto skirtClearance = [&](V3 pos) {
        V3 delta = pos - pelvis_pos;
        const float dz = delta.z;
        delta.z = 0;
        const float r = length(delta);
        if (r < 1.f || dz < -70.f || dz > 14.f) return V3{};
        const float az = std::atan2(delta.y,delta.x) * (kEnvAng / 6.2831853f) + kEnvAng - .5f;
        const float z = std::clamp((dz + 70.f) / 14.f - .5f, 0.f, float(kEnvZ-1));
        float shell = 0;
        for (int a=0; a<2; ++a) for (int h=0; h<2; ++h) {
            const float w = (a ? az-int(az) : 1.f-(az-int(az))) * (h ? z-int(z) : 1.f-(z-int(z)));
            shell += w * live_env[(int(az)+a)%kEnvAng][std::min(int(z)+h,kEnvZ-1)];
        }
        const float gap = std::max(0.f, shell + 2.f - r);
        return delta * (3.f * std::tanh(gap / 3.f) / r);
    };

    // Both systems integrate in component space. Parents are solved first;
    // children inherit their new anchors, not a second angular correction.
    auto verlet = [&](const auto& nd, LinkState& statePoint, Q& swing, V3 anchor, V3 tip, V3 bias, bool layered = false) {
        auto& point = statePoint.tip_pos;
        auto& previous = statePoint.previous;
        if (teleport) {
            previous = point = tip;
            statePoint.last_ref = tip;
            return swing = Q{};
        }
        if (!step_physics) return swing;
        const V3 direction = unit(tip - anchor);
        const float reach = length(tip - anchor);
        const float flex = std::min(1.f, reach / 6.f) * (.35f + .65f * nd.depth);
        const bool train = paired && requires { nd.attach_kind; };
        const float damping = std::exp(-(17.f - 9.f * flex) * (layered ? 1.13f : 1.f) * (train ? 1.17f : 1.f) * dt);
        const float stiffness = 1.f - std::exp(-(13.f - 9.f * flex) * dt / 3.f);
        const V3 carry = (tip - statePoint.last_ref) * (1.f - .68f * flex);
        statePoint.last_ref = tip;
        V3 p = point + (point - previous) * damping + carry + gravity * ((train ? .19f : .14f) * flex * dt * dt);
        previous = point + carry;
        for (int it = 0; it < 3; ++it) {
            p = p + (tip - p) * stiffness;
            V3 contact = p;
            wuwa_live_cloth::resolve_point_capsules(contact, body_caps, body_cap_cnt, nd.clear, 1, bias, .25f);
            if (partner_body_caps && partner_body_cap_count)
                wuwa_live_cloth::resolve_point_capsules(contact, partner_body_caps, partner_body_cap_count, nullptr, 1, {}, .5f);
            if (paired && (layered || !requires { nd.attach_kind; })) {
                // A shaft can straddle a leg even when both ends are clear.
                const V3 mid = anchor + (p-anchor)*.60f;
                V3 interior = peerContact(mid,2.1f);
                V3 outside = peerContact(p,2.1f);
                contact = contact + wuwa_live_cloth::limit_vec(interior*.7f + outside*.35f, reach*.22f);
            }
            p = p + (contact - p) * .36f;
            if (layered) {
                // Spread bending along the fork's stem instead of folding at a short link.
                p = p + (tip - p) * (.04f * (1.f - nd.depth * .45f));
                const V3 mid = (p + anchor) * .5f;
                p = p + (skirtClearance(p) + skirtClearance(mid) * .5f) * .08f;
            }
            const V3 offset = p - anchor;
            const float dist = length(offset);
            p = dist > 1.e-5f ? anchor + offset * (reach / dist) : tip;
        }
        point = p;
        swing = wuwa_live_cloth::shortest_arc(direction, unit(p - anchor));
        return blend < .999f ? wuwa_live_pose::slerp(Q{}, swing, blend) : swing;
    };

    if (run_hair) {
        using namespace wuwa_live_cloth;
        const int n0 = fit_node_ranges[model], n1 = fit_node_ranges[model + 1];
        int h_idx = 0;
        for (int ni = n0; ni < n1 && h_idx < ClothState::kMaxHair; ++ni) {
            const auto& nd = fit_nodes[ni];
            if (nd.group != 1) continue;
            const int b = nd.bone;
            const auto& bw = solved[b];
            const V3 tip = bw.position + rotate(bw.rotation, product(bw.scale, V3{nd.tx, nd.ty, nd.tz}));
            const Q sw = verlet(nd, state.hair[h_idx], state.hair_sw[h_idx], bw.position, tip,
                                rotate(head_rot, V3{nd.bx, nd.by, nd.bz}));
            ++h_idx;
            if (sw.x * sw.x + sw.y * sw.y + sw.z * sw.z > 1.e-10f) {
                const int p = parents[b];
                solved[b].rotation = unit(sw * solved[b].rotation);
                local[b].rotation = unit(inverse(solved[p].rotation) * solved[b].rotation);
                for (int j = ni + 1; j < n1; ++j) {
                    const int cb = fit_nodes[j].bone;
                    if (fit_nodes[j].group != 1) continue;
                    const int cp = parents[cb];
                    solved[cb].position = solved[cp].position + rotate(solved[cp].rotation, product(solved[cp].scale, local[cb].position));
                    solved[cb].rotation = unit(solved[cp].rotation * local[cb].rotation);
                }
            }
        }
    }

    // 6) Bone_Piao sleeve cuffs, lapels, capes, waist sashes, and ribbons (4,592 bones across 73 models!).
    // Gives sleeves/lapels real gravity drape, silky progressive wave lag, and arm/torso/leg collision!
    if (run_piao) {
        using namespace wuwa_live_cloth;
        using namespace wuwa_live_piao;
        const int p0 = piao_ranges[model], p1 = piao_ranges[model + 1];
        const int p_count = std::min(p1 - p0, ClothState::kMaxPiao);
        int ep_cnt = partner_body_cap_count;
        if (partner_body_caps && ep_cnt > 0) {
            V3 pd = pelvis_pos - partner_body_caps[0].a;
            if (dot(pd, pd) > 135.f * 135.f) ep_cnt = 0;
        }

        float train_span[ClothState::kMaxPiao]{};
        long_chain(piao_nodes + p0, p_count, train_span);
        // Identify branched torso trains from the hierarchy, preserving straight ribbons.
        int root[ClothState::kMaxPiao]{}, children[ClothState::kMaxPiao]{};
        bool fork[ClothState::kMaxPiao]{};
        for (int i=0;i<p_count;++i) {
            const int p = piao_nodes[p0+i].parent_node;
            root[i] = p < 0 ? i : root[p];
            if (p >= 0 && ++children[p] == 2) fork[root[i]] = true;
        }
        // Rotation-invariant headwear crown/brim topology scan + universal per-chain hop length budget!
        static thread_local bool piao_rigid[ClothState::kMaxPiao];
        static thread_local V3 piao_dirs[ClothState::kMaxPiao];
        static thread_local unsigned char piao_branch_kids[ClothState::kMaxPiao];
        static thread_local short piao_crown_root[ClothState::kMaxPiao];
        static thread_local unsigned char piao_hop[ClothState::kMaxPiao];
        static thread_local unsigned char piao_chain_hops[ClothState::kMaxPiao];
        for (int pi = 0; pi < p_count; ++pi) {
            piao_rigid[pi] = false;
            piao_branch_kids[pi] = 0;
            piao_crown_root[pi] = -1;
            const auto& nd = piao_nodes[p0 + pi];
            const int pn = nd.parent_node;
            piao_hop[pi] = (pn >= 0 && pn < pi) ? static_cast<unsigned char>(std::min(255, int(piao_hop[pn]) + 1)) : 1;
            piao_chain_hops[pi] = piao_hop[pi];
            const int b = nd.bone;
            if (b <= 0 || b >= bone_count) { piao_dirs[pi] = {0.f, 0.f, -1.f}; continue; }
            const auto& bw = solved[b];
            const V3 anc = bw.position;
            const V3 ref_tip = anc + rotate(bw.rotation, product(bw.scale, V3{nd.tx, nd.ty, nd.tz}));
            piao_dirs[pi] = unit(ref_tip - anc);
        }
        for (int pi = p_count - 1; pi >= 0; --pi) {
            const int pn = piao_nodes[p0 + pi].parent_node;
            if (pn >= 0 && pn < pi && piao_chain_hops[pi] > piao_chain_hops[pn])
                piao_chain_hops[pn] = piao_chain_hops[pi];
        }
        for (int pi = 0; pi < p_count; ++pi) {
            const int pn = piao_nodes[p0 + pi].parent_node;
            if (pn >= 0 && pn < pi) piao_chain_hops[pi] = piao_chain_hops[pn];
        }
        for (int pi = 0; pi < p_count; ++pi) {
            const auto& nd = piao_nodes[p0 + pi];
            if (nd.attach_kind != 5) continue;
            const int pn = nd.parent_node;
            if (pn >= 0 && pn < p_count && piao_nodes[p0 + pn].attach_kind == 5) {
                if (dot(piao_dirs[pi], piao_dirs[pn]) < 0.72f) {
                    if (piao_branch_kids[pn] < 255) ++piao_branch_kids[pn];
                }
            }
        }
        for (int pi = 0; pi < p_count; ++pi) {
            const auto& nd = piao_nodes[p0 + pi];
            if (nd.attach_kind != 5) continue;
            if (piao_branch_kids[pi] >= 2) piao_crown_root[pi] = short(pi);
            else if (nd.parent_node >= 0 && nd.parent_node < pi) piao_crown_root[pi] = piao_crown_root[nd.parent_node];
        }
        const V3 sol_pel = (pelvis_bone >= 0 && pelvis_bone < bone_count) ? solved[pelvis_bone].position : pelvis_pos;

        for (int pi = 0; pi < p_count; ++pi) {
            const auto& nd = piao_nodes[p0 + pi];
            const int b = nd.bone;
            if (b <= 0 || b >= bone_count) continue;
            const auto& bw = solved[b];
            const V3 anc = bw.position;
            const V3 ref_tip = anc + rotate(bw.rotation, product(bw.scale, V3{nd.tx, nd.ty, nd.tz}));
            // CRITICAL: always use live post-parent-propagation direction (NEVER stale pre-loop piao_dirs[pi]!).
            const V3 ref_dir = unit(ref_tip - anc);
            auto& ps = state.piao[pi];
            const float train = nd.attach_kind == 0 ? train_span[pi] : 0.f;
            const bool is_sleeve = (nd.attach_kind == 1 || nd.attach_kind == 2);
            const bool is_head = (nd.attach_kind == 5);
            const bool is_root = (nd.flags & 2) != 0;
            const bool parent_rig = (nd.parent_node >= 0 && nd.parent_node < pi && piao_rigid[nd.parent_node]);
            const int cr_idx = is_head ? piao_crown_root[pi] : -1;
            const V3 ref_down = (cr_idx >= 0) ? piao_dirs[cr_idx] : torso_down;
            const float hang = std::clamp(dot(piao_dirs[pi], ref_down), 0.f, 1.f);
            const bool is_crown = is_head && (piao_branch_kids[pi] >= 2);
            const bool is_hanging_tassel = is_head && !is_crown && (piao_branch_kids[pi] == 0) && (hang >= 0.85f) && !is_rigid_headwear(model, b);
            const bool rigid_hw = is_head && (is_crown || is_rigid_headwear(model, b) || hang < 0.62f || (parent_rig && !is_hanging_tassel));
            piao_rigid[pi] = rigid_hw;
            const float len_f = std::clamp((nd.length - 0.8f) / 3.2f, 0.22f, 1.0f);

            Q sw{};
            if (train > 0.f) {
                sw = verlet(nd, ps, state.piao_sw[pi], anc, ref_tip, {}, c_count > 0 && fork[root[pi]]);
            } else if (!teleport && !step_physics) {
                sw = state.piao_sw[pi];
            } else {
                V3 cur = ref_tip;
                const float max_v = std::clamp(nd.length * 8.5f, 14.f, 95.f);
                if (teleport) {
                    cur = ps.tip_pos = ref_tip; ps.tip_vel = {}; ps.last_ref = ref_tip;
                } else {
                    const V3 raw_rd = ref_tip - ps.last_ref;
                    // Scale max lag displacement strictly by bone length so 1-2cm bones NEVER whip +-40 deg!
                    const float max_rd = std::clamp(nd.length * 0.45f, 0.45f, 6.0f) * (dt / (1.f / 60.f));
                    const V3 ref_delta = limit_vec(raw_rd, max_rd);
                    const float f_base = rigid_hw ? 0.96f : (is_sleeve
                        ? (is_root ? 0.90f : (0.78f + 0.12f * (1.f - nd.depth)))
                        : (is_root ? 0.92f : (0.80f + 0.12f * (1.f - nd.depth))));
                    const float f_eff = rigid_hw ? 0.96f : (f_base + (0.96f - f_base) * (1.f - len_f));
                    // Carry fast stage runs/teleports directly so short bones never lag behind into a pretzel!
                    V3 prev = ps.tip_pos + (raw_rd - ref_delta) + ref_delta * f_eff;
                    const int sub_n = std::clamp(int(std::ceil(dt / 0.004f)), 1, 8);
                    const float sub_dt = dt / float(sub_n);
                    const float len_scale = std::clamp(nd.length / 8.0f, 0.10f, 1.0f);
                    const float damp_rate = rigid_hw ? 18.f : (is_sleeve ? (15.5f - 2.0f * nd.depth) : (16.5f - 2.0f * nd.depth));
                    const float sub_damp = std::exp(-damp_rate * sub_dt);
                    const float g_w = rigid_hw ? 0.f : (is_sleeve ? (0.14f + 0.16f * nd.depth) : (0.12f + 0.14f * nd.depth)) * len_scale * len_f;
                    const float k_sp = rigid_hw ? 900.f : (is_root ? (is_sleeve ? 240.f : 280.f)
                                               : (is_sleeve ? (160.f * (1.f - 0.55f * nd.depth) + 80.f)
                                                            : (185.f * (1.f - 0.55f * nd.depth) + 90.f)));
                    const V3 g_acc = gravity * g_w;
                    V3 v = limit_vec(ps.tip_vel, max_v);
                    cur = prev;
                    for (int si = 0; si < sub_n; ++si) {
                        v = limit_vec((v + (g_acc + (ref_tip - cur) * k_sp) * sub_dt) * sub_damp, max_v);
                        cur = cur + v * sub_dt;
                        V3 d = cur - anc; float dl = length(d);
                        cur = dl > 1e-4f ? (anc + d * (nd.length / dl)) : ref_tip;
                    }
                    ps.tip_vel = limit_vec(v, max_v);
                    ps.last_ref = ref_tip;
                }
                if (body_cap_cnt > 0 && !rigid_hw) {
                    bool hit = false;
                    resolve_point_capsules(cur, body_caps, body_cap_cnt, nd.clear, 1, {}, 0.25f * len_f, nullptr, &hit);
                    if (ep_cnt > 0) {
                        bool hp = false;
                        resolve_point_capsules(cur, partner_body_caps, ep_cnt, nullptr, 1, {}, 0.50f * len_f, nullptr, &hp);
                        hit = hit || hp;
                    }
                    // Smoothly interpolated outward skirt envelope push (zero bin-edge jumps, scaled to bone length!).
                    if (c_count > 0 && nd.attach_kind == 0) {
                        const float dz = cur.z - sol_pel.z;
                        if (dz >= -70.f && dz <= 14.f) {
                            const float fz = std::clamp((dz + 70.f) / 14.f - 0.5f, 0.f, float(kEnvZ - 1));
                            const int zb0 = int(std::floor(fz)), zb1 = std::min(kEnvZ - 1, zb0 + 1);
                            const float tz = fz - float(zb0);
                            const float dx = cur.x - sol_pel.x, dy = cur.y - sol_pel.y;
                            const float r_cur = std::hypot(dx, dy);
                            if (r_cur > 1.f) {
                                float a = std::atan2(dy, dx);
                                if (a < 0.f) a += 6.2831853f;
                                const float fa = a * (float(kEnvAng) / 6.2831853f) - 0.5f;
                                const int ab0 = (int(std::floor(fa)) % kEnvAng + kEnvAng) % kEnvAng;
                                const int ab1 = (ab0 + 1) % kEnvAng;
                                const float ta = fa - std::floor(fa);
                                auto bilerp = [&](const float env[kEnvAng][kEnvZ]) {
                                    const float e0 = env[ab0][zb0] * (1.f - ta) + env[ab1][zb0] * ta;
                                    const float e1 = env[ab0][zb1] * (1.f - ta) + env[ab1][zb1] * ta;
                                    return e0 * (1.f - tz) + e1 * tz;
                                };
                                const float env_l = bilerp(live_env), env_r = bilerp(rest_env);
                                const float r_ref = std::hypot(ref_tip.x - sol_pel.x, ref_tip.y - sol_pel.y);
                                if (env_l - env_r > 0.45f && env_r > 2.f && r_ref >= env_r * 0.85f && r_cur < env_l + 0.35f * len_f) {
                                    const float max_step = std::min(1.0f, nd.length * 0.32f);
                                    const float push_r = std::min(env_l + 0.35f * len_f, r_cur + max_step);
                                    cur.x = sol_pel.x + dx * (push_r / r_cur);
                                    cur.y = sol_pel.y + dy * (push_r / r_cur);
                                    hit = true;
                                }
                            }
                        }
                    }
                    if (hit) {
                        V3 d = cur - anc; float dl = length(d);
                        cur = dl > 1e-4f ? (anc + d * (nd.length / dl)) : ref_tip;
                        ps.tip_vel = ps.tip_vel * 0.40f;
                    }
                }
                const V3 sim_dir = unit(cur - anc);
                // Chain-budgeted swing limit: guarantees NO multi-bone chain ever curls into a 160-200 deg spiral!
                const float chain_budget = is_sleeve ? 58.f : 50.f;
                const float per_joint = chain_budget / float(std::max(1, int(piao_chain_hops[pi])));
                const float taper = 0.75f + 0.50f * nd.depth;
                const float max_deg = rigid_hw ? 4.f : (std::clamp(per_joint * taper, 6.f, is_sleeve ? 22.f : 18.f) * len_f);
                Q unc_sw = shortest_arc(ref_dir, sim_dir);
                Q raw_sw = clamp_swing(unc_sw, max_deg * radians);
                bool clamped = (raw_sw.w > unc_sw.w + 1e-4f);
                if (!teleport) {
                    const float max_slew = std::clamp(7.5f * (dt / (1.f / 60.f)), 3.f, 16.f) * radians;
                    Q lim_sw = slew_limit_quat(state.piao_sw[pi], raw_sw, max_slew);
                    if (std::abs(lim_sw.w - raw_sw.w) > 1e-4f) clamped = true;
                    raw_sw = lim_sw;
                }
                if (clamped) ps.tip_vel = ps.tip_vel * 0.25f;
                // Reconstruct tip strictly ON the clamped cone (eliminates 180-deg antipodal flip & strobing!).
                ps.tip_pos = anc + rotate(raw_sw, ref_dir) * nd.length;
                sw = (blend < 0.999f) ? wuwa_live_pose::slerp(Q{}, raw_sw, blend) : raw_sw;
                state.piao_sw[pi] = raw_sw;
            }
            if (train > 0.f || sw.w < 0.999995f) {
                const int p = parents[b];
                solved[b].rotation = unit(sw * solved[b].rotation);
                local[b].rotation = unit(inverse(solved[p].rotation) * solved[b].rotation);
                // Propagate rotation cleanly to any child Piao bones further down this same chain!
                for (int j = pi + 1; j < p_count; ++j) {
                    const int cb = piao_nodes[p0 + j].bone;
                    if (cb <= 0 || cb >= bone_count) continue;
                    const int cp = parents[cb];
                    solved[cb].position = solved[cp].position + rotate(solved[cp].rotation, product(solved[cp].scale, local[cb].position));
                    solved[cb].rotation = unit(solved[cp].rotation * local[cb].rotation);
                }
            }
        }
    }

    state.model = model;
    state.initialized = true;
}

} // namespace wuwa_live_sdf
