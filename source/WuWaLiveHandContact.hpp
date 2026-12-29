#pragma once
// Universal, symmetric two-person hand contact magnet IK for MMD duet playback.
// Works identically on curated .wld pairs and arbitrary mixed-height .part pairings
// with ZERO shared mutable state and ZERO character/song hardcoding.
// Both actors independently evaluate the exact same authored world-space pose at
// frame.time and greedily pair closest palms, so side 0 and side 1 converge smoothly
// to the same contact midpoint.
#include "WuWaLivePoseMath.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace wuwa_live_hand_contact {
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

struct Config {
    float enter_cm{42.f};      // start pulling gently when palms come within 42 cm
    float full_cm{30.f};       // reach full symmetric blend below 30 cm (closes 26-30cm gap cleanly)
    float touch_gap_cm{1.5f};  // target palm-center spacing (palms genuinely kiss without passing through)
    float max_pull_cm{24.f};   // safety cap per hand so accidental arm passes never yank
    float max_swing_deg{60.f}; // cap shoulder/elbow swing angle
    float clav_max_deg{14.f};  // gentle clavicle reach assist for shorter girl models
    float reach_ratio{0.99f};  // preserve slight natural elbow bend (never rigid rod)
};

struct Stats {
    int engaged_hands{};
    float min_before_cm{999.f};
    float min_after_cm{999.f};
};

inline Q shortest_arc_clamped(V3 from, V3 to, float max_rad) {
    const float fl = length(from), tl = length(to);
    if (fl < 1e-5f || tl < 1e-5f) return {};
    const V3 a = from * (1.f / fl), b = to * (1.f / tl);
    const float d = std::clamp(dot(a, b), -1.f, 1.f);
    if (d > 0.999995f) return {};
    Q q;
    if (d < -0.999995f) {
        V3 o = std::abs(a.x) < 0.8f ? cross(a, V3{1.f, 0.f, 0.f}) : cross(a, V3{0.f, 1.f, 0.f});
        o = unit(o);
        q = {o.x, o.y, o.z, 0.f};
    } else {
        const V3 c = cross(a, b);
        q = unit(Q{c.x, c.y, c.z, 1.f + d});
    }
    if (q.w < 0.f) q = {-q.x, -q.y, -q.z, -q.w};
    const float s = std::sqrt(std::max(0.f, 1.f - q.w * q.w));
    const float half = 0.5f * max_rad;
    if (s > std::sin(half) && s > 1e-6f) {
        const float sc = std::sin(half) / s;
        q = {q.x * sc, q.y * sc, q.z * sc, std::cos(half)};
    }
    return q;
}

inline bool solve_two_bone_limb_ik(
    Transform* local, Transform* world, const short* parents,
    int cl_b, int up_b, int fo_b, int ha_b, V3 end_goal, float blend_w, const Config& cfg,
    const V3* bind_pole_hint = nullptr, bool* out_unreachable = nullptr, float* out_residual_cm = nullptr) {
    if (out_unreachable) *out_unreachable = false;
    if (out_residual_cm) *out_residual_cm = 0.f;
    if (up_b <= 0 || fo_b <= 0 || ha_b <= 0 || blend_w <= 1e-5f) return false;
    const int up_p = parents[up_b];
    if (up_p < 0) return false;

    const V3 init_end = world[ha_b].position;
    const V3 blended_goal = init_end + (end_goal - init_end) * std::clamp(blend_w, 0.f, 1.f);

    // Gentle clavicle reach assist when target approaches arm length (disabled for legs via cl_b < 0 or clav_max_deg <= 0).
    if (cl_b > 0 && parents[cl_b] >= 0 && parents[up_b] == cl_b && cfg.clav_max_deg > 0.1f) {
        const float l1_0 = length(world[fo_b].position - world[up_b].position);
        const float l2_0 = length(world[ha_b].position - world[fo_b].position);
        const float reach_now = length(blended_goal - world[up_b].position);
        const float need_ext = smooth_weight((reach_now / std::max(l1_0 + l2_0, 1e-3f) - 0.84f) / 0.16f) * blend_w;
        if (need_ext > 0.01f) {
            const V3 c_pos = world[cl_b].position;
            const V3 c_to_s = world[up_b].position - c_pos;
            const V3 c_to_g = blended_goal - c_pos;
            const Q dq_c = shortest_arc_clamped(c_to_s, c_to_g, cfg.clav_max_deg * need_ext * radians);
            if (dq_c.w < 0.999995f) {
                const Q new_c_wrot = unit(dq_c * world[cl_b].rotation);
                local[cl_b].rotation = unit(inverse(world[parents[cl_b]].rotation) * new_c_wrot);
                world[cl_b].rotation = new_c_wrot;
                world[up_b].position = c_pos + rotate(dq_c, c_to_s);
                world[up_b].rotation = unit(dq_c * world[up_b].rotation);
                world[fo_b].position = c_pos + rotate(dq_c, world[fo_b].position - c_pos);
                world[fo_b].rotation = unit(dq_c * world[fo_b].rotation);
                world[ha_b].position = c_pos + rotate(dq_c, world[ha_b].position - c_pos);
                world[ha_b].rotation = unit(dq_c * world[ha_b].rotation);
            }
        }
    }

    const V3 s_pos = world[up_b].position;
    const V3 e_pos = world[fo_b].position;
    const V3 w_pos = world[ha_b].position;
    const V3 u_vec = e_pos - s_pos;
    const V3 f_vec = w_pos - e_pos;
    const float l1 = length(u_vec), l2 = length(f_vec);
    if (l1 < 5.f || l2 < 5.f) return false;

    const V3 target_vec = blended_goal - s_pos;
    const float raw_d = length(target_vec);
    if (raw_d < 1e-4f) return false;
    const float min_r = std::abs(l1 - l2) + 2.0f;
    const float max_r = (l1 + l2) * cfg.reach_ratio;
    const bool clamped_far = length(end_goal - s_pos) > max_r + 1e-3f;
    const float d = std::clamp(raw_d, min_r, max_r);
    const V3 t_dir = target_vec * (1.f / raw_d);

    // Keep the elbow/knee bending cleanly in its authored plane (zero flipping!),
    // falling back to bind-pose bend plane when nearly straight/collinear.
    V3 pole = u_vec - t_dir * dot(u_vec, t_dir);
    if (length(pole) < 1e-2f) {
        V3 cur_sw = e_pos - s_pos;
        V3 orig_sw = w_pos - s_pos;
        pole = cur_sw - orig_sw * (dot(cur_sw, orig_sw) / std::max(dot(orig_sw, orig_sw), 1e-4f));
    }
    if (length(pole) < 1e-2f && bind_pole_hint) {
        const V3 bh = *bind_pole_hint;
        pole = bh - t_dir * dot(bh, t_dir);
    }
    if (length(pole) < 1e-3f) {
        pole = std::abs(t_dir.z) < 0.8f ? cross(t_dir, V3{0.f, 0.f, 1.f}) : cross(t_dir, V3{1.f, 0.f, 0.f});
    }
    const V3 p_dir = unit(pole);

    const float cos_a = std::clamp((l1 * l1 + d * d - l2 * l2) / (2.f * l1 * d), -1.f, 1.f);
    const float sin_a = std::sqrt(std::max(0.f, 1.f - cos_a * cos_a));
    const V3 new_e = s_pos + (t_dir * cos_a + p_dir * sin_a) * l1;
    const V3 new_w = s_pos + t_dir * d;

    const float max_rad = cfg.max_swing_deg * radians;
    const Q old_h_wrot = world[ha_b].rotation;
    const Q old_u_wrot = world[up_b].rotation;
    const Q old_f_wrot = world[fo_b].rotation;

    const Q dq_u = shortest_arc_clamped(u_vec, new_e - s_pos, max_rad);
    const Q new_u_wrot = unit(dq_u * old_u_wrot);
    local[up_b].rotation = unit(inverse(world[up_p].rotation) * new_u_wrot);
    world[up_b].rotation = new_u_wrot;

    const V3 new_e_actual = s_pos + rotate(dq_u, u_vec);
    const V3 cur_f_vec = rotate(dq_u, f_vec);
    const V3 desired_f = new_w - new_e_actual;
    const Q dq_f = shortest_arc_clamped(cur_f_vec, desired_f, max_rad);
    const Q new_f_wrot = unit(dq_f * unit(dq_u * old_f_wrot));
    local[fo_b].rotation = unit(inverse(new_u_wrot) * new_f_wrot);
    world[fo_b].position = new_e_actual;
    world[fo_b].rotation = new_f_wrot;

    // Preserve authored palm/ankle world orientation so wrists/ankles never twist unnaturally.
    local[ha_b].rotation = unit(inverse(new_f_wrot) * old_h_wrot);
    world[ha_b].position = new_e_actual + rotate(dq_f, cur_f_vec);
    world[ha_b].rotation = old_h_wrot;
    if (out_unreachable) *out_unreachable = clamped_far;
    if (out_residual_cm) *out_residual_cm = length(world[ha_b].position - end_goal);
    return true;
}

inline bool solve_two_bone_arm_ik(
    Transform* local, Transform* world, const short* parents,
    int cl_b, int up_b, int fo_b, int ha_b, V3 wrist_goal, float blend_w, const Config& cfg) {
    // Passive hand magnet pre-blends wrist_goal before calling, so pass blend_w=1 for goal position
    // while keeping clavicle scaling tied to the caller's reach weight.
    Config c = cfg;
    c.clav_max_deg *= std::clamp(blend_w, 0.f, 1.f);
    return solve_two_bone_limb_ik(local, world, parents, cl_b, up_b, fo_b, ha_b, wrist_goal, 1.f, c);
}

inline V3 compute_palm_vector(const Transform* w, int cnt, const int* mp, int hand_side) {
    if (!w || !mp || hand_side < 0 || hand_side > 1) return {};
    const int up = mp[7 + 4 * hand_side], fo = mp[8 + 4 * hand_side], ha = mp[9 + 4 * hand_side];
    if (up < 0 || fo < 0 || ha < 0 || up >= cnt || fo >= cnt || ha >= cnt) return {};
    V3 kn_sum{}; int kn_cnt = 0;
    const int fbase = 22 + 15 * hand_side;
    for (int fi = 0; fi < 5; ++fi) {
        const int kb = mp[fbase + fi * 3];
        if (kb > 0 && kb < cnt) {
            const V3 rel = w[kb].position - w[ha].position;
            const float rl = length(rel);
            if (rl > 1.5f && rl < 14.f) { kn_sum = kn_sum + rel; ++kn_cnt; }
        }
    }
    if (kn_cnt > 0) return kn_sum * (0.68f / float(kn_cnt));
    const float arm_len = length(w[fo].position - w[up].position) + length(w[ha].position - w[fo].position);
    const float off = std::clamp(arm_len * 0.11f, 4.5f, 7.2f);
    return unit(w[ha].position - w[fo].position) * off;
}

inline Stats apply(
    Transform* my_local, Transform* my_world, int my_model, int my_count,
    const short* my_parents, const int* my_mapped,
    const Transform* peer_world, int peer_model, int peer_count,
    const int* peer_mapped,
    float fade, const Config& cfg = {},
    const float* my_hand_weight = nullptr, const float* peer_hand_weight = nullptr) {
    Stats st{};
    if (fade <= 0.001f || my_model < 0 || peer_model < 0 || !my_parents || !my_mapped || !peer_mapped) return st;
    (void)my_count; (void)peer_count;

    // mapped indices: L arm = [6,7,8,9], R arm = [10,11,12,13] (clav, upper, fore, hand)
    // finger proximal knuckles: L = [22,25,28,31,34], R = [37,40,43,46,49] (real palm center!)
    struct HandInfo { int cl, up, fo, ha; V3 wrist, palm_vec, palm; bool ok; };
    auto read_hands = [](const Transform* w, int cnt, const int* mp, HandInfo out[2]) {
        for (int s = 0; s < 2; ++s) {
            const int cl = mp[6 + 4 * s], up = mp[7 + 4 * s], fo = mp[8 + 4 * s], ha = mp[9 + 4 * s];
            if (up < 0 || fo < 0 || ha < 0 || up >= cnt || fo >= cnt || ha >= cnt) { out[s] = {}; continue; }
            const float arm_len = length(w[fo].position - w[up].position) + length(w[ha].position - w[fo].position);
            V3 kn_sum{}; int kn_cnt = 0;
            const int fbase = 22 + 15 * s;
            for (int fi = 0; fi < 5; ++fi) {
                const int kb = mp[fbase + fi * 3];
                if (kb > 0 && kb < cnt) {
                    const V3 rel = w[kb].position - w[ha].position;
                    const float rl = length(rel);
                    if (rl > 1.5f && rl < 14.f) { kn_sum = kn_sum + rel; ++kn_cnt; }
                }
            }
            V3 pvec{};
            if (kn_cnt > 0) {
                pvec = kn_sum * (0.68f / float(kn_cnt)); // true knuckle/palm center (immune to bent wrists!)
            } else {
                const float off = std::clamp(arm_len * 0.11f, 4.5f, 7.2f);
                pvec = unit(w[ha].position - w[fo].position) * off;
            }
            out[s] = {cl, up, fo, ha, w[ha].position, pvec, w[ha].position + pvec, arm_len > 15.f};
        }
    };

    HandInfo me[2], pe[2];
    read_hands(my_world, my_count, my_mapped, me);
    read_hands(peer_world, peer_count, peer_mapped, pe);

    // Build all 4 pairwise palm distances and pick disjoint closest pairs greedily.
    // Because both actors see the exact same un-modified poses, pairing is 100% symmetric!
    struct Cand { int i, j; float d; };
    Cand cands[4]{};
    int cn = 0;
    for (int i = 0; i < 2; ++i) {
        if (!me[i].ok) continue;
        for (int j = 0; j < 2; ++j) {
            if (!pe[j].ok) continue;
            const float d = length(me[i].palm - pe[j].palm);
            st.min_before_cm = std::min(st.min_before_cm, d);
            cands[cn++] = {i, j, d};
        }
    }
    std::sort(cands, cands + cn, [](const Cand& a, const Cand& b) {
        if (std::abs(a.d - b.d) > 1e-4f) return a.d < b.d;
        return a.i < b.i || (a.i == b.i && a.j < b.j);
    });

    bool used_me[2]{}, used_pe[2]{};
    for (int k = 0; k < cn; ++k) {
        const auto& c = cands[k];
        if (used_me[c.i] || used_pe[c.j]) continue;
        if (c.d >= cfg.enter_cm) break;
        used_me[c.i] = used_pe[c.j] = true;
        if (c.d <= cfg.touch_gap_cm + 0.05f) {
            st.min_after_cm = std::min(st.min_after_cm, c.d);
            continue;
        }
        const float mw = my_hand_weight ? std::clamp(my_hand_weight[c.i], 0.f, 1.f) : 1.f;
        const float pw = peer_hand_weight ? std::clamp(peer_hand_weight[c.j], 0.f, 1.f) : 1.f;
        const float pair_allow = std::min(mw, pw);
        const float w = smooth_weight((cfg.enter_cm - c.d) / (cfg.enter_cm - cfg.full_cm)) * fade * pair_allow;
        if (w <= 0.001f) continue;

        const V3 dir = (pe[c.j].palm - me[c.i].palm) * (1.f / c.d);
        const float pull = std::min(0.5f * (c.d - cfg.touch_gap_cm) * w, cfg.max_pull_cm);
        const V3 palm_goal = me[c.i].palm + dir * pull;
        const V3 wrist_goal = palm_goal - me[c.i].palm_vec;
        if (solve_two_bone_arm_ik(my_local, my_world, my_parents, me[c.i].cl, me[c.i].up, me[c.i].fo, me[c.i].ha, wrist_goal, w, cfg)) {
            ++st.engaged_hands;
            const V3 new_palm = my_world[me[c.i].ha].position + me[c.i].palm_vec;
            st.min_after_cm = std::min(st.min_after_cm, length(new_palm - pe[c.j].palm));
        }
    }
    return st;
}

} // namespace wuwa_live_hand_contact
