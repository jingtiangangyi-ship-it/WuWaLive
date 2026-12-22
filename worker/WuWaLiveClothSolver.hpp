#pragma once
// Unified XPBD chain + tapered-capsule hard-projection cloth & hair solver.
// Shared by:
//   - Plan B: offline high-precision dance baker (240 Hz, fitted skin-sample vertices)
//   - Plan C: real-time solver for unbaked dances, lifts/interactions, and Studio actors
// Writes local rotations only; never modifies bone positions or scales.
#include "WuWaLiveClothFit.hpp"
#ifdef WUWA_CLOTH_OFFLINE_SAMPLES
#include "WuWaLiveClothSamples.hpp"
#endif
#include <algorithm>
#include <cmath>
#include <cstring>

namespace wuwa_live_cloth {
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
using wuwa_live_pose::smooth_weight;
using wuwa_live_pose::unit;

inline bool fitted_supported(int model) {
    return model >= 0 && model + 1 < int(std::size(fit_node_ranges)) &&
           fit_cap_ranges[model] < fit_cap_ranges[model + 1] &&
           fit_node_ranges[model] < fit_node_ranges[model + 1];
}

inline Q shortest_arc(V3 from, V3 to) {
    const float fl = length(from), tl = length(to);
    if (fl < 1e-5f || tl < 1e-5f) return {};
    const V3 a = from * (1.f / fl), b = to * (1.f / tl);
    const float d = std::clamp(dot(a, b), -1.f, 1.f);
    if (d > 0.999995f) return {};
    if (d < -0.999995f) {
        V3 ortho = std::abs(a.x) < 0.8f ? cross(a, V3{1.f, 0.f, 0.f}) : cross(a, V3{0.f, 1.f, 0.f});
        ortho = unit(ortho);
        return {ortho.x, ortho.y, ortho.z, 0.f};
    }
    const V3 c = cross(a, b);
    return unit(Q{c.x, c.y, c.z, 1.f + d});
}

inline Q clamp_swing(Q q, float max_rad) {
    q = unit(q);
    if (q.w < 0.f) q = {-q.x, -q.y, -q.z, -q.w};
    const float s = std::sqrt(std::max(0.f, 1.f - q.w * q.w));
    const float half = 0.5f * max_rad;
    if (s <= std::sin(half) || s < 1e-6f) return q;
    const float scale = std::sin(half) / s;
    return {q.x * scale, q.y * scale, q.z * scale, std::cos(half)};
}

inline V3 limit_vec(V3 v, float max_len) {
    const float l2 = dot(v, v);
    return l2 > max_len * max_len ? v * (max_len / std::sqrt(l2)) : v;
}

struct TaperedCapsule {
    V3 a{}, ab{};
    float inv_l2{}, ra{}, rb{};
    unsigned char region{};
};

inline int build_capsules(TaperedCapsule* dst, const Transform* world, int model, float inflate = 0.f) {
    const int first = fit_cap_ranges[model], end = fit_cap_ranges[model + 1];
    int n = 0;
    for (int i = first; i < end; ++i) {
        const auto& c = fit_caps[i];
        V3 pa = world[c.a].position + rotate(world[c.a].rotation, product(world[c.a].scale, V3{c.ox, c.oy, c.oz}));
        V3 pb = (c.a == c.b) ? pa : world[c.b].position;
        V3 ab = pb - pa;
        float l2 = dot(ab, ab);
        dst[n++] = {pa, ab, l2 > 1e-5f ? (1.f / l2) : 0.f, std::max(0.5f, c.ra + inflate), std::max(0.5f, c.rb + inflate), c.region};
    }
    return n;
}

inline bool resolve_point_capsules(
    V3& p, const TaperedCapsule* caps, int cap_count, const unsigned char* clear_arr,
    int group, V3 bias_dir, float margin, V3* out_normal = nullptr, bool* out_hit = nullptr) {
    bool hit_any = false;
    V3 acc_n{};
    float total_w = 0.f;
    for (int ci = 0; ci < cap_count; ++ci) {
        const auto& c = caps[ci];
        if (group == 2 && c.region == 6) continue; // skirts ignore head sphere
        float clear_scale = 1.f;
        if (clear_arr) {
            const int cb = clear_arr[ci];
            if (cb == 0) continue;
            clear_scale = float(cb) * (1.f / 255.f);
        }
        const V3 rel = p - c.a;
        const float t = c.inv_l2 > 0.f ? std::clamp(dot(rel, c.ab) * c.inv_l2, 0.f, 1.f) : 0.f;
        const V3 closest = c.a + c.ab * t;
        // Apply margin ONLY when capsule is fully clear in rest pose (clear_scale >= 0.99);
        // tight rest-pose joints keep zero forced inflation so waistbands never balloon!
        const float eff_margin = clear_arr ? (clear_scale >= 0.99f ? margin : 0.f) : margin;
        const float r = (c.ra + (c.rb - c.ra) * t) * clear_scale + eff_margin;
        const V3 diff = p - closest;
        const float d2 = dot(diff, diff);
        if (d2 >= r * r) continue;

        V3 n{};
        float d = 0.f;
        if (d2 > 1e-6f) {
            d = std::sqrt(d2);
            n = diff * (1.f / d);
        } else if (dot(bias_dir, bias_dir) > 0.04f) {
            n = unit(bias_dir);
        } else {
            n = {1.f, 0.f, 0.f};
        }
        // Keep back hair / front skirt on their authored torso/head side (never shortcut through chest/skull!).
        // Do NOT force leg normals against pelvis bias: skirts naturally wrap around either side of a moving thigh/calf.
        const float bl = dot(bias_dir, bias_dir);
        if (bl > 0.25f && (c.region == 3 || c.region == 6)) {
            const float facing = dot(n, bias_dir);
            if (facing < -0.10f) {
                n = unit(bias_dir + (n - bias_dir * facing) * 0.55f);
            }
        }
        const float depth = r - d;
        p = closest + n * r;
        hit_any = true;
        acc_n = acc_n + n * depth;
        total_w += depth;
    }
    if (out_hit) *out_hit = hit_any;
    if (out_normal && hit_any && total_w > 1e-6f) *out_normal = unit(acc_n);
    return hit_any;
}

struct SolverConfig {
    int substeps{2};
    int iterations{3};
    bool use_skin_samples{false};
    float margin_skirt{0.65f};
    float margin_hair{0.35f};
    float partner_margin{0.85f};
    float world_follow_skirt{0.86f};
    float world_follow_hair{0.86f};
    float gravity_skirt{0.10f};
    float gravity_hair{0.15f};
    float damping_skirt{11.5f};
    float damping_hair{11.5f};
    float max_skirt_deg{62.f};
    float max_hair_deg{56.f};
    float blend_weight{1.f};
    bool reset{false};
};

struct SolverState {
    static constexpr int kMaxNodes = 512;
    V3 tip_pos[kMaxNodes]{};
    V3 tip_vel[kMaxNodes]{};
    V3 last_ref[kMaxNodes]{};
    V3 root_ref{};
    Q last_swing[kMaxNodes]{};
    bool initialized{false};
    int model{-1};
    uint64_t session{};
    float prev_time{};

    void clear() {
        std::memset(tip_pos, 0, sizeof(tip_pos));
        std::memset(tip_vel, 0, sizeof(tip_vel));
        std::memset(last_ref, 0, sizeof(last_ref));
        for (int i = 0; i < kMaxNodes; ++i) last_swing[i] = {};
        root_ref = {};
        initialized = false;
        model = -1;
        session = 0;
        prev_time = 0.f;
    }
};

// Solve cloth & hair in component space of the current actor.
// `local`: incoming local pose transforms (modified in-place for cloth/hair bone rotations only).
// `world_base`: component-space transforms computed from `local` before solving.
// `partner_caps`: optional partner body capsules transformed into this actor's component space.
inline void solve_cloth(
    Transform* local,
    Transform* world_base,
    int model,
    int bone_count,
    const short* parents,
    const int* mapped_joints, // slots[0..21] or CrossRig-compatible pelvis/head
    int pelvis_bone,
    int head_bone,
    SolverState& state,
    float elapsed,
    const SolverConfig& cfg,
    const TaperedCapsule* partner_caps = nullptr,
    int partner_cap_count = 0) {
    (void)mapped_joints;
    if (!fitted_supported(model) || bone_count <= 0 || bone_count > 512) return;
    const int n0 = fit_node_ranges[model], n1 = fit_node_ranges[model + 1];
    const int node_count = n1 - n0;
    if (node_count <= 0 || node_count > SolverState::kMaxNodes) return;

    const float blend = std::clamp(cfg.blend_weight, 0.f, 1.f);
    if (blend <= 0.f) return;

    const float dt_total = std::clamp(elapsed, 0.f, 0.08f);
    const bool do_reset = cfg.reset || !state.initialized || state.model != model || dt_total <= 1e-5f;

    // Build own body tapered capsules in current component space.
    TaperedCapsule own_caps[kFittedCapsulesPerModel];
    const int own_cap_count = build_capsules(own_caps, world_base, model, 0.f);

    // Component-space downward gravity (in UE character component space, -Z is down;
    // when tilted/inverted/lifted, actor world rotation is handled by passing local gravity or keeping -Z).
    const V3 gravity{0.f, 0.f, -980.f};

    // Per-node workspace (thread_local avoids stack overflow and heap allocs in render callbacks).
    static thread_local V3 anchor[SolverState::kMaxNodes];
    static thread_local V3 ref_tip[SolverState::kMaxNodes];
    static thread_local V3 ref_dir[SolverState::kMaxNodes];
    static thread_local V3 cur_pos[SolverState::kMaxNodes];
    static thread_local V3 prev_pos[SolverState::kMaxNodes];
    static thread_local V3 bias_w[SolverState::kMaxNodes];
    static thread_local float inv_mass[SolverState::kMaxNodes];
    static thread_local float attach_k[SolverState::kMaxNodes];
    static thread_local bool hit_flag[SolverState::kMaxNodes];
    static thread_local V3 hit_norm[SolverState::kMaxNodes];
    static thread_local float max_rad[SolverState::kMaxNodes];

    const Q pelvis_rot = (pelvis_bone >= 0 && pelvis_bone < bone_count) ? world_base[pelvis_bone].rotation : Q{};
    const Q head_rot = (head_bone >= 0 && head_bone < bone_count) ? world_base[head_bone].rotation : pelvis_rot;
    const V3 torso_down = (pelvis_bone >= 0 && head_bone >= 0 && pelvis_bone < bone_count && head_bone < bone_count)
        ? unit(world_base[pelvis_bone].position - world_base[head_bone].position)
        : V3{0.f, 0.f, -1.f};
    const float upright_dot = std::max(0.f, dot(torso_down, V3{0.f, 0.f, -1.f}));

    // Compute anchor & reference tip for every node in topological order.
    for (int i = 0; i < node_count; ++i) {
        const auto& nd = fit_nodes[n0 + i];
        const int b = nd.bone;
        const auto& bw = world_base[b];
        anchor[i] = bw.position;
        ref_tip[i] = bw.position + rotate(bw.rotation, product(bw.scale, V3{nd.tx, nd.ty, nd.tz}));
        ref_dir[i] = unit(ref_tip[i] - anchor[i]);
        const bool hair = (nd.group == 1);
        const Q ref_q = hair ? head_rot : pelvis_rot;
        bias_w[i] = rotate(ref_q, V3{nd.bx, nd.by, nd.bz});
        // Deeper segments are lighter/freer to swing; roots remain anchored cleanly to prevent wild popping.
        inv_mass[i] = 0.55f + 0.45f * nd.depth;
        if (hair) {
            // Protect hair roots (bangs/crown silhouette), soften mid-length & tips for natural drape.
            attach_k[i] = (nd.flags & 2) ? 0.65f : std::max(0.10f, 0.42f * (1.f - 0.72f * nd.depth));
            max_rad[i] = cfg.max_hair_deg * radians * (0.45f + 0.55f * nd.depth);
        } else {
            // Skirt: roots follow pelvis cleanly (no ripped waistbands!), mid/hem bend generously to clear legs.
            // Crucially, per-segment relative max angle is smaller for long multi-segment chains so strips bend as smooth arcs!
            attach_k[i] = (nd.flags & 2) ? 0.50f : std::max(0.08f, 0.30f * (1.f - 0.70f * nd.depth));
            max_rad[i] = cfg.max_skirt_deg * radians * ((nd.flags & 2) ? 0.72f : (0.50f + 0.35f * nd.depth));
        }
    }

    // Check for large teleportation between frames (reset velocity cleanly to avoid explosions).
    bool teleport = do_reset;
    if (!teleport) {
        const V3 cur_root = (pelvis_bone >= 0 && pelvis_bone < bone_count) ? world_base[pelvis_bone].position : V3{};
        if (length(cur_root - state.root_ref) > 85.f) teleport = true;
    }

    if (teleport) {
        for (int i = 0; i < node_count; ++i) {
            cur_pos[i] = ref_tip[i];
            prev_pos[i] = ref_tip[i];
            state.tip_pos[i] = ref_tip[i];
            state.tip_vel[i] = {};
            state.last_ref[i] = ref_tip[i];
            state.last_swing[i] = {};
        }
    }

    const int substeps = teleport ? 1 : std::max(1, cfg.substeps + (dt_total > 0.025f ? 1 : 0));
    const int iters = std::max(1, cfg.iterations);
    const float h = teleport ? 1.f / 60.f : (dt_total / float(substeps));
    const int s0 = fit_seam_ranges[model], s1 = fit_seam_ranges[model + 1];
    // Fast broadphase: ignore partner capsules if their pelvis is far from ours!
    int eff_partner_count = partner_cap_count;
    if (partner_caps && partner_cap_count > 0 && pelvis_bone >= 0 && pelvis_bone < bone_count) {
        const V3 my_pelvis = world_base[pelvis_bone].position;
        const V3 pd = my_pelvis - partner_caps[0].a;
        if (dot(pd, pd) > 135.f * 135.f) eff_partner_count = 0;
    }

    // Helper: hard collision check on one node segment + optional real skinned sample vertices!
    auto collide_node = [&](int i, V3& tip, const V3& anc) -> bool {
        const auto& nd = fit_nodes[n0 + i];
        const bool hair = (nd.group == 1);
        const float margin = hair ? cfg.margin_hair : cfg.margin_skirt;
        bool any = false;
        V3 net_push{};
        float max_push = 0.f;

        // 1) Segment samples along bone -> tip (including leaf virtual extension!)
        const V3 seg = tip - anc;
        const float seg_len = std::max(nd.length, 1e-4f);
        for (float u : {0.38f, 0.72f, 1.0f}) {
            V3 sp = anc + seg * u;
            V3 orig = sp;
            V3 n_out{};
            bool h_own = false;
            resolve_point_capsules(sp, own_caps, own_cap_count, nd.clear, nd.group, bias_w[i], margin, &n_out, &h_own);
            if (partner_caps && eff_partner_count > 0) {
                bool h_p = false;
                V3 np{};
                resolve_point_capsules(sp, partner_caps, eff_partner_count, nullptr, nd.group, bias_w[i], cfg.partner_margin, &np, &h_p);
                if (h_p) {
                    if (!h_own) n_out = np;
                    h_own = true;
                }
            }
            if (h_own) {
                V3 delta = sp - orig;
                float pl = length(delta);
                if (pl > 1e-4f) {
                    // Use gentle lever gain (<=1.25) so a slight root contact never rips an entire skirt strip outward!
                    float gain = std::clamp(1.f / std::max(u, 0.65f), 1.f, 1.25f);
                    V3 scaled = delta * gain;
                    float sl = length(scaled);
                    if (sl > max_push) {
                        max_push = sl;
                        net_push = scaled;
                    }
                    any = true;
                    hit_norm[i] = n_out;
                }
            }
        }

#ifdef WUWA_CLOTH_OFFLINE_SAMPLES
        // 2) Offline high-precision mode: project real extreme/innermost skin vertices directly!
        if (cfg.use_skin_samples && nd.sample_end > nd.sample_start) {
            const V3 base_dir = ref_dir[i];
            const V3 cur_dir = unit(tip - anc);
            const Q sw = shortest_arc(base_dir, cur_dir);
            const Q bone_rot = sw * world_base[nd.bone].rotation;
            const V3 bone_scale = world_base[nd.bone].scale;
            V3 best_push{};
            float best_len = 0.f;
            for (int si = nd.sample_start; si < nd.sample_end; ++si) {
                const auto& smp = fit_samples[si];
                V3 v_local = {smp.lx, smp.ly, smp.lz};
                V3 sp = anc + rotate(bone_rot, product(bone_scale, v_local));
                V3 orig = sp;
                V3 n_out{};
                bool h_own = false;
                resolve_point_capsules(sp, own_caps, own_cap_count, smp.clear, nd.group, bias_w[i], margin, &n_out, &h_own);
                if (partner_caps && eff_partner_count > 0) {
                    bool h_p = false;
                    V3 np{};
                    resolve_point_capsules(sp, partner_caps, eff_partner_count, nullptr, nd.group, bias_w[i], cfg.partner_margin, &np, &h_p);
                    if (h_p) {
                        if (!h_own) n_out = np;
                        h_own = true;
                    }
                }
                if (h_own) {
                    V3 delta = sp - orig;
                    float pl = length(delta);
                    if (pl > 1e-4f) {
                        float arm = std::max(length(sp - anc), seg_len * 0.65f);
                        // Scale displacement at vertex lever arm to equivalent tip displacement (capped to avoid ripping strips!).
                        V3 tip_push = delta * std::clamp(seg_len / arm, 0.25f, 1.25f);
                        // Keep tangential component perpendicular to current bone edge so rotation actually resolves it.
                        tip_push = tip_push - cur_dir * dot(tip_push, cur_dir);
                        float tpl = length(tip_push);
                        if (tpl > best_len) {
                            best_len = tpl;
                            best_push = tip_push;
                            hit_norm[i] = n_out;
                        }
                    }
                }
            }
            if (best_len > max_push) {
                max_push = best_len;
                net_push = best_push;
                any = true;
            }
        }
#endif

        if (any) {
            tip = tip + limit_vec(net_push, seg_len * 1.35f);
            // Re-project tip back onto exact bone length sphere around anchor!
            V3 d = tip - anc;
            float dl = length(d);
            if (dl > 1e-4f) tip = anc + d * (seg_len / dl);
            hit_flag[i] = true;
        }
        return any;
    };

    // Temporary anchor tracking for child bones moved by parent rotations within a substep.
    static thread_local V3 dyn_anc[SolverState::kMaxNodes];
    static thread_local Q dyn_rot[SolverState::kMaxNodes];

    auto update_chain_anchors = [&]() {
        for (int i = 0; i < node_count; ++i) {
            const auto& nd = fit_nodes[n0 + i];
            const int pn = nd.parent_node;
            Q p_delta{};
            if (pn < 0) {
                dyn_anc[i] = anchor[i];
            } else {
                const auto& pnd = fit_nodes[n0 + pn];
                p_delta = dyn_rot[pn] * inverse(world_base[pnd.bone].rotation);
                const V3 local_off = rotate(inverse(world_base[pnd.bone].rotation), anchor[i] - anchor[pn]);
                dyn_anc[i] = dyn_anc[pn] + rotate(dyn_rot[pn], local_off);
            }
            const V3 chain_ref_dir = rotate(p_delta, ref_dir[i]);
            const V3 sim_d = unit(cur_pos[i] - dyn_anc[i]);
            const Q sw = clamp_swing(shortest_arc(chain_ref_dir, sim_d), max_rad[i]);
            dyn_rot[i] = unit(sw * p_delta * world_base[nd.bone].rotation);
        }
    };

    if (teleport) {
        // Static/reset frame: immediately resolve rest collisions so frame 0 never clips!
        std::fill_n(hit_flag, node_count, false);
        for (int it = 0; it < iters + 2; ++it) {
            update_chain_anchors();
            for (int i = 0; i < node_count; ++i) {
                const auto& nd = fit_nodes[n0 + i];
                // Keep exact bone length from animated anchor
                V3 d = cur_pos[i] - dyn_anc[i];
                float dl = length(d);
                cur_pos[i] = dl > 1e-4f ? (dyn_anc[i] + d * (nd.length / dl)) : (dyn_anc[i] + ref_dir[i] * nd.length);
                collide_node(i, cur_pos[i], dyn_anc[i]);
                // Keep swing within generous limit
                V3 sd = unit(cur_pos[i] - dyn_anc[i]);
                Q sw = clamp_swing(shortest_arc(ref_dir[i], sd), max_rad[i]);
                cur_pos[i] = dyn_anc[i] + rotate(sw, ref_dir[i]) * nd.length;
                dyn_rot[i] = unit(sw * world_base[nd.bone].rotation);
            }
            // Horizontal seam smoothing so adjacent skirt panels fan together cleanly!
            for (int si = s0; si < s1; ++si) {
                const auto& sm = fit_seams[si];
                const int a = sm.a, b = sm.b;
                const V3 edge = cur_pos[b] - cur_pos[a];
                const float dist = length(edge);
                if (dist < 1e-4f) continue;
                const float min_d = sm.rest * 0.85f;
                const float max_d = sm.rest * 1.08f;
                float target = dist < min_d ? min_d : (dist > max_d ? max_d : dist);
                if (target == dist) continue;
                const float corr = (dist - target) * 0.35f * sm.strength;
                // Do not pull a colliding panel back into a leg!
                const float wa = hit_flag[a] ? 0.15f : 0.5f;
                const float wb = hit_flag[b] ? 0.15f : 0.5f;
                const float ws = wa + wb;
                const V3 push = edge * (corr / dist);
                cur_pos[a] = cur_pos[a] + push * (wa / ws);
                cur_pos[b] = cur_pos[b] - push * (wb / ws);
            }
        }
        // Final hard pass guarantees collided vertices never get pulled back in by seams.
        update_chain_anchors();
        for (int i = 0; i < node_count; ++i) {
            collide_node(i, cur_pos[i], dyn_anc[i]);
            state.tip_pos[i] = cur_pos[i];
            state.tip_vel[i] = {};
            state.last_ref[i] = ref_tip[i];
        }
    } else {
        for (int step = 0; step < substeps; ++step) {
            const float alpha_t = float(step + 1) / float(substeps);
            std::fill_n(hit_flag, node_count, false);

            // Predict step: KawaiiPhysics-style WorldDamping follow + hierarchical parent-relative rest target!
            // Using parent-solved delta prevents lower skirt/hair segments from fighting their parent and crumpling back into legs.
            update_chain_anchors();
            for (int i = 0; i < node_count; ++i) {
                const auto& nd = fit_nodes[n0 + i];
                const bool hair = (nd.group == 1);
                const float damp = std::exp(-(hair ? cfg.damping_hair : cfg.damping_skirt) * h);
                const float g_w = hair ? cfg.gravity_hair : cfg.gravity_skirt;
                const float follow = hair ? cfg.world_follow_hair : cfg.world_follow_skirt;
                const float prev_alpha = float(step) / float(substeps);
                const V3 prev_step_ref = state.last_ref[i] + (ref_tip[i] - state.last_ref[i]) * prev_alpha;
                const V3 step_ref = state.last_ref[i] + (ref_tip[i] - state.last_ref[i]) * alpha_t;
                const V3 ref_delta = step_ref - prev_step_ref;
                // Desired tip follows parent's solved swing cleanly so skirt strips drape smoothly instead of S-bending!
                V3 target_tip = step_ref;
                const int pn = nd.parent_node;
                if (pn >= 0) {
                    const auto& pnd = fit_nodes[n0 + pn];
                    const Q p_delta = dyn_rot[pn] * inverse(world_base[pnd.bone].rotation);
                    target_tip = dyn_anc[i] + rotate(p_delta, ref_dir[i]) * nd.length;
                }
                const float f_eff = std::clamp(follow + (1.f - follow) * 0.45f * (1.f - nd.depth), 0.f, 0.96f);
                prev_pos[i] = state.tip_pos[i] + ref_delta * f_eff;
                V3 v = limit_vec(state.tip_vel[i], 220.f) * damp;
                const V3 base_g = gravity * (g_w * (hair ? (0.20f + 0.80f * nd.depth) : (0.22f + 0.78f * nd.depth)));
                const float k_spring = hair ? (520.f * attach_k[i] + 115.f) : (420.f * attach_k[i] + 88.f);
                V3 acc = base_g * (1.f - 0.75f * upright_dot) + (target_tip - prev_pos[i]) * k_spring;
                v = limit_vec(v + acc * h, 220.f);
                cur_pos[i] = prev_pos[i] + v * h;
            }

        auto project_node_cone = [&](int i) {
            const auto& nd = fit_nodes[n0 + i];
            V3 chain_ref_dir = ref_dir[i];
            const int pn = nd.parent_node;
            Q p_delta{};
            if (pn >= 0) {
                p_delta = dyn_rot[pn] * inverse(world_base[fit_nodes[n0 + pn].bone].rotation);
                chain_ref_dir = rotate(p_delta, ref_dir[i]);
            }
            const V3 sim_d = unit(cur_pos[i] - dyn_anc[i]);
            const Q sw = clamp_swing(shortest_arc(chain_ref_dir, sim_d), max_rad[i]);
            cur_pos[i] = dyn_anc[i] + rotate(sw, chain_ref_dir) * nd.length;
            dyn_rot[i] = unit(sw * p_delta * world_base[nd.bone].rotation);
        };
        for (int it = 0; it < iters; ++it) {
            update_chain_anchors();
            // 1) Bone length + smooth parent-relative cone clamp
            for (int i = 0; i < node_count; ++i) {
                const auto& nd = fit_nodes[n0 + i];
                V3 d = cur_pos[i] - dyn_anc[i];
                float dl = length(d);
                cur_pos[i] = dl > 1e-4f ? (dyn_anc[i] + d * (nd.length / dl)) : (dyn_anc[i] + ref_dir[i] * nd.length);
                project_node_cone(i);
            }
            // 2) Horizontal seam constraints (shared skin triangles!)
            for (int si = s0; si < s1; ++si) {
                const auto& sm = fit_seams[si];
                const int a = sm.a, b = sm.b;
                const V3 edge = cur_pos[b] - cur_pos[a];
                const float dist = length(edge);
                if (dist < 1e-4f) continue;
                const float min_d = sm.rest * 0.85f;
                const float max_d = sm.rest * 1.08f;
                float target = dist < min_d ? min_d : (dist > max_d ? max_d : dist);
                if (target == dist) continue;
                const float corr = (dist - target) * 0.40f * sm.strength;
                const float wa = hit_flag[a] ? 0.12f : inv_mass[a];
                const float wb = hit_flag[b] ? 0.12f : inv_mass[b];
                const float ws = wa + wb;
                const V3 push = edge * (corr / dist);
                cur_pos[a] = cur_pos[a] + push * (wa / ws);
                cur_pos[b] = cur_pos[b] - push * (wb / ws);
            }
            // 3) Hard capsule collision projection (own + partner + optional skin vertices!)
            update_chain_anchors();
            for (int i = 0; i < node_count; ++i) {
                const auto& nd = fit_nodes[n0 + i];
                V3 d = cur_pos[i] - dyn_anc[i];
                float dl = length(d);
                cur_pos[i] = dl > 1e-4f ? (dyn_anc[i] + d * (nd.length / dl)) : (dyn_anc[i] + ref_dir[i] * nd.length);
                collide_node(i, cur_pos[i], dyn_anc[i]);
                project_node_cone(i);
            }
        }

            // Velocity update with contact normal damping (no energetic bounce / jitter!).
            for (int i = 0; i < node_count; ++i) {
                V3 v = (cur_pos[i] - prev_pos[i]) * (1.f / h);
                if (hit_flag[i]) {
                    const float vn = dot(v, hit_norm[i]);
                    if (vn < 0.f) v = v - hit_norm[i] * vn;
                    // Also damp tangential sliding velocity modestly to emulate fabric friction on legs
                    v = v * 0.72f;
                }
                state.tip_pos[i] = cur_pos[i];
                state.tip_vel[i] = limit_vec(v, 320.f);
            }
        }
    }

    // Final hard guarantee: recompute anchors cleanly & write local rotations in skeleton order.
    static thread_local Transform solved[512];
    static thread_local int node_of_bone[512];
    std::fill_n(node_of_bone, bone_count, -1);
    for (int i = 0; i < node_count; ++i) node_of_bone[fit_nodes[n0 + i].bone] = i;

    solved[0] = world_base[0];
    for (int k = 1; k < bone_count; ++k) {
        const int p = parents[k];
        const auto& pw = solved[p];
        solved[k].position = pw.position + rotate(pw.rotation, product(pw.scale, local[k].position));
        solved[k].rotation = unit(pw.rotation * local[k].rotation);
        solved[k].scale = world_base[k].scale;

        const int ni = node_of_bone[k];
        if (ni < 0) continue;
        const auto& nd = fit_nodes[n0 + ni];
        const V3 cur_anc = solved[k].position;
        V3 tip = state.tip_pos[ni];
        // One final length + collision projection from exact solved anchor!
        V3 d = tip - cur_anc;
        float dl = length(d);
        tip = dl > 1e-4f ? (cur_anc + d * (nd.length / dl)) : (cur_anc + ref_dir[ni] * nd.length);
        collide_node(ni, tip, cur_anc);
        state.tip_pos[ni] = tip;

        // Current un-swung tip direction (accounts for parent rotation!)
        const V3 base_dir_now = unit(rotate(solved[k].rotation, product(solved[k].scale, V3{nd.tx, nd.ty, nd.tz})));
        const V3 target_dir = unit(tip - cur_anc);
        Q sw = clamp_swing(shortest_arc(base_dir_now, target_dir), max_rad[ni]);
        if (blend < 0.999f) sw = wuwa_live_pose::slerp(Q{}, sw, blend);
        solved[k].rotation = unit(sw * solved[k].rotation);
        local[k].rotation = unit(inverse(pw.rotation) * solved[k].rotation);
        state.last_swing[ni] = sw;
        state.last_ref[ni] = ref_tip[ni];
    }

    state.root_ref = (pelvis_bone >= 0 && pelvis_bone < bone_count) ? world_base[pelvis_bone].position : V3{};
    state.model = model;
    state.initialized = true;
}

} // namespace wuwa_live_cloth
