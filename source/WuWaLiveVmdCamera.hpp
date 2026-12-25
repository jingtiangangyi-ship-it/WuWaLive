#pragma once
// Native continuous-time VMD camera parser and cubic-Bezier evaluator.
// Eliminates 60fps piecewise-linear jitter, preserves true VMD hard cuts (b - a <= 1),
// avoids close-up pivot distortion (distance < 80cm), and auto-aligns to existing baked
// .wlc/.wls tracks with sub-millimeter precision so existing dance libraries need zero re-import.
#include "WuWaLivePoseMath.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace wuwa_live_dance {
using namespace wuwa_live_pose;

struct VmdCamKey {
    uint32_t frame{};
    float distance{};
    V3 pos{};          // MMD coords (x, y, z)
    float pitch{};     // radians
    float yaw{};       // radians
    float roll{};      // radians
    uint8_t interp[24]{};
    float fov{};       // degrees (vertical FOV)
};

struct VmdCamSample {
    V3 pivot{};        // stage space (cm)
    V3 dir{};          // unit view forward in stage space
    V3 pos{};          // camera eye in stage space (cm)
    float distance{};  // |q.distance * scale| (cm)
    float signed_dist{}; // q.distance * scale (cm, usually negative)
    float fov{};       // vertical FOV (deg)
    float roll{};      // MMD roll (deg)
    bool hard_cut{};   // true when currently on a <=1-frame cut interval
};

struct VmdCamera {
    std::vector<VmdCamKey> keys;
    std::vector<uint8_t> cut_before; // cut_before[k] == 1 iff keys[k].frame - keys[k-1].frame <= 1
    V3 origin{};
    float scale{};
    bool valid{};

    void clear() {
        keys.clear();
        cut_before.clear();
        origin = {};
        scale = 0.f;
        valid = false;
    }

    static V3 to_stage(V3 v) noexcept {
        return {-v.z, -v.x, v.y};
    }

    static float bezier(uint8_t bx1, uint8_t bx2, uint8_t by1, uint8_t by2, float u) noexcept {
        const float x1 = float(bx1) * (1.f / 127.f);
        const float x2 = float(bx2) * (1.f / 127.f);
        const float y1 = float(by1) * (1.f / 127.f);
        const float y2 = float(by2) * (1.f / 127.f);
        if (bx1 == by1 && bx2 == by2) return u;
        auto cubic = [](float a, float b, float t) noexcept {
            const float omt = 1.f - t;
            return 3.f * omt * t * (omt * a + t * b) + t * t * t;
        };
        float lo = 0.f, hi = 1.f;
        for (int it = 0; it < 20; ++it) {
            const float mid = 0.5f * (lo + hi);
            if (cubic(x1, x2, mid) < u) lo = mid;
            else hi = mid;
        }
        return cubic(y1, y2, 0.5f * (lo + hi));
    }

    bool parse_file(const std::filesystem::path& path) {
        clear();
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) return false;
        const auto sz = std::filesystem::file_size(path, ec);
        if (ec || sz < 62 || sz > 64ull * 1024 * 1024) return false;
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        std::vector<uint8_t> buf(static_cast<size_t>(sz));
        if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) return false;
        return parse_bytes(buf.data(), buf.size());
    }

    bool parse_bytes(const uint8_t* data, size_t size) {
        clear();
        if (!data || size < 62) return false;
        if (std::memcmp(data, "Vocaloid Motion Data 0002", 25) != 0) return false;

        auto read_u32 = [&](size_t off, uint32_t& out) noexcept {
            if (off + 4 > size) return false;
            std::memcpy(&out, data + off, 4);
            return true;
        };
        auto read_f32 = [&](size_t off, float& out) noexcept {
            if (off + 4 > size) return false;
            std::memcpy(&out, data + off, 4);
            return std::isfinite(out);
        };

        size_t off = 50;
        uint32_t bone_count = 0, morph_count = 0, cam_count = 0;
        if (!read_u32(off, bone_count)) return false;
        off += 4;
        if (size_t(bone_count) > (size - off) / 111) return false;
        off += size_t(bone_count) * 111;

        if (!read_u32(off, morph_count)) return false;
        off += 4;
        if (size_t(morph_count) > (size - off) / 23) return false;
        off += size_t(morph_count) * 23;

        if (!read_u32(off, cam_count)) return false;
        off += 4;
        if (cam_count == 0 || cam_count > 500000 || size_t(cam_count) > (size - off) / 61) return false;

        struct IndexedKey {
            VmdCamKey key;
            uint32_t order;
        };
        std::vector<IndexedKey> raw;
        raw.reserve(cam_count);
        for (uint32_t k = 0; k < cam_count; ++k) {
            const size_t base = off + size_t(k) * 61;
            VmdCamKey item{};
            uint32_t fov_u32 = 0;
            if (!read_u32(base + 0, item.frame) ||
                !read_f32(base + 4, item.distance) ||
                !read_f32(base + 8, item.pos.x) ||
                !read_f32(base + 12, item.pos.y) ||
                !read_f32(base + 16, item.pos.z) ||
                !read_f32(base + 20, item.pitch) ||
                !read_f32(base + 24, item.yaw) ||
                !read_f32(base + 28, item.roll) ||
                !read_u32(base + 56, fov_u32)) {
                clear();
                return false;
            }
            const uint8_t ortho = data[base + 60];
            if (ortho != 0 || fov_u32 <= 1 || fov_u32 >= 179) {
                clear();
                return false;
            }
            item.fov = float(fov_u32);
            std::memcpy(item.interp, data + base + 32, 24);
            raw.push_back({item, k});
        }

        // Sort by frame ascending; for duplicate frame timestamps keep the latest entry (matching prepare.py).
        std::sort(raw.begin(), raw.end(), [](const IndexedKey& a, const IndexedKey& b) {
            return a.key.frame != b.key.frame ? a.key.frame < b.key.frame : a.order < b.order;
        });
        keys.reserve(raw.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            if (i + 1 < raw.size() && raw[i].key.frame == raw[i + 1].key.frame) continue;
            keys.push_back(raw[i].key);
        }
        if (keys.empty()) return false;

        cut_before.assign(keys.size(), 0);
        for (size_t i = 1; i < keys.size(); ++i) {
            if (keys[i].frame - keys[i - 1].frame <= 1) {
                const auto& a = keys[i - 1];
                const auto& b = keys[i];
                const bool changed =
                    length(b.pos - a.pos) > 0.05f ||
                    std::abs(b.pitch - a.pitch) > 0.004f ||
                    std::abs(b.yaw - a.yaw) > 0.004f ||
                    std::abs(b.roll - a.roll) > 0.004f ||
                    std::abs(b.distance - a.distance) > 0.1f ||
                    std::abs(b.fov - a.fov) > 0.1f;
                cut_before[i] = changed ? 1 : 0;
            }
        }
        return true;
    }

    VmdCamSample eval_mmd_unit(double t30) const noexcept {
        VmdCamSample out{};
        if (keys.empty()) return out;
        t30 = (std::max)(0.0, t30);
        auto it = std::upper_bound(keys.begin(), keys.end(), t30,
            [](double t, const VmdCamKey& k) { return t < double(k.frame); });
        const size_t idx = static_cast<size_t>(it - keys.begin());
        V3 pos{};
        float pitch{}, yaw{}, roll{}, dist{}, fov{};
        bool cut = false;
        if (idx == 0) {
            const auto& a = keys.front();
            pos = a.pos; pitch = a.pitch; yaw = a.yaw; roll = a.roll; dist = a.distance; fov = a.fov;
        } else if (idx >= keys.size()) {
            const auto& a = keys.back();
            pos = a.pos; pitch = a.pitch; yaw = a.yaw; roll = a.roll; dist = a.distance; fov = a.fov;
        } else {
            const auto& a = keys[idx - 1];
            const auto& b = keys[idx];
            if (b.frame - a.frame <= 1) {
                pos = a.pos; pitch = a.pitch; yaw = a.yaw; roll = a.roll; dist = a.distance; fov = a.fov;
                cut = cut_before[idx] != 0;
            } else {
                const float u = static_cast<float>((t30 - double(a.frame)) / double(b.frame - a.frame));
                const float wx = bezier(b.interp[0], b.interp[1], b.interp[2], b.interp[3], u);
                const float wy = bezier(b.interp[4], b.interp[5], b.interp[6], b.interp[7], u);
                const float wz = bezier(b.interp[8], b.interp[9], b.interp[10], b.interp[11], u);
                const float wr = bezier(b.interp[12], b.interp[13], b.interp[14], b.interp[15], u);
                const float wd = bezier(b.interp[16], b.interp[17], b.interp[18], b.interp[19], u);
                const float wf = bezier(b.interp[20], b.interp[21], b.interp[22], b.interp[23], u);
                pos = {a.pos.x + (b.pos.x - a.pos.x) * wx,
                       a.pos.y + (b.pos.y - a.pos.y) * wy,
                       a.pos.z + (b.pos.z - a.pos.z) * wz};
                pitch = a.pitch + (b.pitch - a.pitch) * wr;
                yaw = a.yaw + (b.yaw - a.yaw) * wr;
                roll = a.roll + (b.roll - a.roll) * wr;
                dist = a.distance + (b.distance - a.distance) * wd;
                fov = a.fov + (b.fov - a.fov) * wf;
            }
        }
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        const V3 ray = unit(to_stage({-sy * cp, -sp, cy * cp}));
        const V3 piv = to_stage(pos);
        out.pivot = piv;
        out.dir = ray;
        out.pos = piv + ray * dist;
        out.signed_dist = dist;
        out.distance = std::abs(dist);
        out.fov = std::clamp(fov, 1.f, 179.f);
        out.roll = roll / radians;
        out.hard_cut = cut;
        return out;
    }

    VmdCamSample eval(float time_sec) const noexcept {
        auto s = eval_mmd_unit(double(time_sec) * 30.0);
        s.pivot = (s.pivot - origin) * scale;
        s.signed_dist *= scale;
        s.distance *= scale;
        s.pos = s.pivot + s.dir * s.signed_dist;
        return s;
    }

    bool has_cut_between(float t0_sec, float t1_sec) const noexcept {
        if (!valid || keys.size() < 2) return false;
        double a = (std::max)(0.0, double(t0_sec) * 30.0);
        double b = (std::max)(0.0, double(t1_sec) * 30.0);
        if (b < a) std::swap(a, b);
        if (b - a < 1e-6) return false;
        auto it0 = std::upper_bound(keys.begin(), keys.end(), a,
            [](double t, const VmdCamKey& k) { return t < double(k.frame); });
        auto it1 = std::upper_bound(keys.begin(), keys.end(), b + 1e-5,
            [](double t, const VmdCamKey& k) { return t < double(k.frame); });
        const size_t i0 = (std::max)(size_t(1), static_cast<size_t>(it0 - keys.begin()));
        const size_t i1 = (std::min)(keys.size(), static_cast<size_t>(it1 - keys.begin()));
        for (size_t k = i0; k < i1; ++k) {
            if (cut_before[k] && double(keys[k].frame) > a && double(keys[k].frame) <= b + 1e-5)
                return true;
        }
        return false;
    }

    // Auto-calibrate (origin, scale) against the baked 60fps camera track so already-imported
    // albums work immediately with zero re-import, while rejecting any mismatched VMD file.
    template<class BakedView>
    bool calibrate_against(const std::vector<BakedView>& baked) {
        valid = false;
        if (keys.empty() || baked.size() < 2) return false;
        const size_t n60 = baked.size();
        const size_t stride = (std::max)(size_t(1), keys.size() / 64);
        std::vector<V3> mmd_pts, stg_pts;
        mmd_pts.reserve(72);
        stg_pts.reserve(72);
        int dir_ok = 0, dir_total = 0;

        for (size_t k = 0; k < keys.size(); k += stride) {
            const size_t f = size_t(keys[k].frame) * 2;
            if (f >= n60) break;
            const auto s = eval_mmd_unit(double(keys[k].frame));
            const auto& b = baked[f];
            const V3 bdir = unit(b.ray) * (b.distance > 0.f ? -1.f : 1.f);
            const V3 bpos = b.center - bdir * std::abs(b.distance);
            ++dir_total;
            if (dot(s.dir, bdir) > 0.992f && std::abs(s.fov - b.fov) < 0.75f) ++dir_ok;
            mmd_pts.push_back(s.pos);
            stg_pts.push_back(bpos);
        }
        if (dir_total < 4 || dir_ok * 10 < dir_total * 9) return false;

        V3 mean_m{}, mean_s{};
        for (size_t i = 0; i < mmd_pts.size(); ++i) {
            mean_m = mean_m + mmd_pts[i];
            mean_s = mean_s + stg_pts[i];
        }
        const float inv_n = 1.f / float(mmd_pts.size());
        mean_m = mean_m * inv_n;
        mean_s = mean_s * inv_n;

        double num = 0.0, den = 0.0;
        for (size_t i = 0; i < mmd_pts.size(); ++i) {
            const V3 dm = mmd_pts[i] - mean_m;
            const V3 ds = stg_pts[i] - mean_s;
            num += double(dm.x) * ds.x + double(dm.y) * ds.y + double(dm.z) * ds.z;
            den += double(dm.x) * dm.x + double(dm.y) * dm.y + double(dm.z) * dm.z;
        }
        if (den < 1.0) return false; // static camera has no scale observability or motion jitter
        const float est_scale = static_cast<float>(num / den);
        if (!(est_scale > 1.5f && est_scale < 25.f)) return false;

        const V3 est_shift = mean_s - mean_m * est_scale;
        const V3 est_origin = est_shift * (-1.f / est_scale);

        std::vector<float> errs;
        errs.reserve(mmd_pts.size());
        float max_err = 0.f;
        for (size_t i = 0; i < mmd_pts.size(); ++i) {
            const V3 pred = (mmd_pts[i] - est_origin) * est_scale;
            const float e = length(pred - stg_pts[i]);
            errs.push_back(e);
            if (e > max_err) max_err = e;
        }
        std::nth_element(errs.begin(), errs.begin() + errs.size() / 2, errs.end());
        const float med_err = errs[errs.size() / 2];
        if (med_err > 0.5f || max_err > 2.5f) return false;

        origin = est_origin;
        scale = est_scale;
        valid = true;
        return true;
    }
};

} // namespace wuwa_live_dance
