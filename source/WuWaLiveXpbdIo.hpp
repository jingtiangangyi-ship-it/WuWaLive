#pragma once
// Zero-dependency binary codec for Stage 3 XPBD Rebake pre-evaluated task input (WXR1).
// Shared identically by xpbd/cpp/native_clip_io.cpp (solver input adapter) and
// source/WuWaLiveXpbdRebake.hpp (runtime exporter), keeping xpbd_solver.cpp 100% frozen.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace wuwa_live_wxr1 {

inline constexpr uint32_t kVersion = 1u;
inline constexpr int kMinFrames = 2;
inline constexpr int kMaxFrames = 108000;
inline constexpr int kMinBones = 54;
inline constexpr int kMaxBones = 512;

struct Wxr1Data {
    int frames{};
    int sides{};
    int models[2]{-1, -1};
    int counts[2]{};
    float basis[2][4]{}; // xyzw unit quaternion
    std::vector<float> roots[2]; // frames * 3
    std::vector<float> quats[2]; // frames * counts[s] * 4
};

inline uint64_t fnv1a_update(uint64_t h, const void* ptr, size_t n) noexcept {
    const auto* b = static_cast<const unsigned char*>(ptr);
    for (size_t i = 0; i < n; ++i) h = (h ^ uint64_t(b[i])) * 1099511628211ull;
    return h;
}

inline bool is_wxr1_file(const std::filesystem::path& path) noexcept {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    char magic[4]{};
    return bool(in.read(magic, 4)) && std::memcmp(magic, "WXR1", 4) == 0;
}

inline bool write_wxr1(const std::filesystem::path& path, const Wxr1Data& data, std::string& err) {
    if (data.frames < kMinFrames || data.frames > kMaxFrames || data.sides < 1 || data.sides > 2) {
        err = "WXR1 invalid dimensions";
        return false;
    }
    for (int s = 0; s < data.sides; ++s) {
        if (data.models[s] < 0 || data.counts[s] < kMinBones || data.counts[s] > kMaxBones) {
            err = "WXR1 invalid model/bone count";
            return false;
        }
        if (data.roots[s].size() != size_t(data.frames) * 3u ||
            data.quats[s].size() != size_t(data.frames) * size_t(data.counts[s]) * 4u) {
            err = "WXR1 buffer size mismatch";
            return false;
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) { err = "WXR1 cannot open output"; return false; }
    uint64_t hash = 14695981039346656037ull;
    auto put = [&](const void* ptr, size_t n) {
        out.write(reinterpret_cast<const char*>(ptr), static_cast<std::streamsize>(n));
        hash = fnv1a_update(hash, ptr, n);
    };
    const char magic[4]{'W', 'X', 'R', '1'};
    const int32_t meta[3]{int32_t(kVersion), int32_t(data.frames), int32_t(data.sides)};
    put(magic, 4);
    put(meta, sizeof(meta));
    for (int s = 0; s < data.sides; ++s) {
        const int32_t sm[2]{int32_t(data.models[s]), int32_t(data.counts[s])};
        put(sm, sizeof(sm));
        put(data.basis[s], sizeof(float) * 4u);
        put(data.roots[s].data(), data.roots[s].size() * sizeof(float));
        put(data.quats[s].data(), data.quats[s].size() * sizeof(float));
    }
    out.write(reinterpret_cast<const char*>(&hash), sizeof(hash));
    out.flush();
    if (!out) { err = "WXR1 write failed"; return false; }
    return true;
}

inline bool read_wxr1(const std::filesystem::path& path, int expectedLead, int expectedReply,
                      Wxr1Data& out, std::string& err) {
    out = {};
    std::error_code ec;
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec || sz < 24u || sz > (512ull << 20)) { err = "WXR1 bad file size"; return false; }
    std::ifstream in(path, std::ios::binary);
    if (!in) { err = "WXR1 open failed"; return false; }
    std::vector<unsigned char> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
        err = "WXR1 read failed";
        return false;
    }
    if (std::memcmp(buf.data(), "WXR1", 4) != 0) { err = "WXR1 bad magic"; return false; }
    const uint64_t calc = fnv1a_update(14695981039346656037ull, buf.data(), buf.size() - 8u);
    uint64_t stored = 0;
    std::memcpy(&stored, buf.data() + buf.size() - 8u, 8u);
    if (calc != stored) { err = "WXR1 checksum mismatch"; return false; }

    size_t off = 4u;
    auto take = [&](void* dst, size_t n) noexcept {
        if (off + n > buf.size() - 8u) return false;
        std::memcpy(dst, buf.data() + off, n);
        off += n;
        return true;
    };
    int32_t meta[3]{};
    if (!take(meta, sizeof(meta))) { err = "WXR1 truncated header"; return false; }
    if (meta[0] != int32_t(kVersion) || meta[1] < kMinFrames || meta[1] > kMaxFrames ||
        meta[2] < 1 || meta[2] > 2) {
        err = "WXR1 invalid header fields";
        return false;
    }
    out.frames = meta[1];
    out.sides = meta[2];
    const int expectedSides = expectedReply < 0 ? 1 : 2;
    if (expectedLead >= 0 && out.sides != expectedSides) {
        err = "WXR1 sides mismatch";
        return false;
    }
    for (int s = 0; s < out.sides; ++s) {
        int32_t sm[2]{};
        if (!take(sm, sizeof(sm)) || !take(out.basis[s], sizeof(float) * 4u)) {
            err = "WXR1 truncated side header";
            return false;
        }
        out.models[s] = sm[0];
        out.counts[s] = sm[1];
        const int expModel = s ? expectedReply : expectedLead;
        if (expModel >= 0 && out.models[s] != expModel) {
            err = "WXR1 model mismatch";
            return false;
        }
        if (out.counts[s] < kMinBones || out.counts[s] > kMaxBones) {
            err = "WXR1 bone count out of range";
            return false;
        }
        const float bnorm = out.basis[s][0] * out.basis[s][0] + out.basis[s][1] * out.basis[s][1] +
                            out.basis[s][2] * out.basis[s][2] + out.basis[s][3] * out.basis[s][3];
        if (!std::isfinite(bnorm) || std::abs(bnorm - 1.f) > 0.005f) {
            err = "WXR1 invalid basis quaternion";
            return false;
        }
        const size_t rootFloats = size_t(out.frames) * 3u;
        const size_t quatFloats = size_t(out.frames) * size_t(out.counts[s]) * 4u;
        out.roots[s].resize(rootFloats);
        out.quats[s].resize(quatFloats);
        if (!take(out.roots[s].data(), rootFloats * sizeof(float)) ||
            !take(out.quats[s].data(), quatFloats * sizeof(float))) {
            err = "WXR1 truncated frame payload";
            return false;
        }
        for (size_t i = 0; i < rootFloats; ++i) {
            if (!std::isfinite(out.roots[s][i]) || std::abs(out.roots[s][i]) > 20000.f) {
                err = "WXR1 non-finite root";
                return false;
            }
        }
        for (size_t i = 0; i < quatFloats; i += 4u) {
            const float x = out.quats[s][i + 0], y = out.quats[s][i + 1],
                        z = out.quats[s][i + 2], w = out.quats[s][i + 3];
            const float n2 = x * x + y * y + z * z + w * w;
            if (!std::isfinite(n2) || std::abs(n2 - 1.f) > 0.005f) {
                err = "WXR1 non-unit bone quaternion";
                return false;
            }
        }
    }
    if (off != buf.size() - 8u) { err = "WXR1 trailing bytes"; return false; }
    return true;
}

} // namespace wuwa_live_wxr1
