// Keep Clip::load (distributeRoll + prepare_floor) bit-identical to WuWaLive.addon64 (/fp:precise),
// while xpbd_solver.cpp remains 100% frozen at /fp:fast /arch:AVX2!
#pragma float_control(precise, on)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include "WuWaLiveDance.hpp"
#include "WuWaLiveXpbdIo.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace xpbd_io {
struct NativeClipData {
    int frames{};
    int sides{};
    int models[2]{-1, -1};
    int counts[2]{};
    float basis[2][4]{}; // xyzw
    std::vector<float> roots[2];   // frames * 3
    std::vector<float> quats[2];   // frames * count * 4
};

static bool load_wxr1_into_native(const std::filesystem::path& path, int lead, int reply,
                                  NativeClipData& out, std::string& err) {
    wuwa_live_wxr1::Wxr1Data wxr{};
    if (!wuwa_live_wxr1::read_wxr1(path, lead, reply, wxr, err)) return false;
    for (int s = 0; s < wxr.sides; ++s) {
        const int id = wxr.models[s];
        if (id < 0 || id >= int(std::size(wuwa_live_pose::detail_rigs)) ||
            wuwa_live_pose::detail_rigs[size_t(id)].count != wxr.counts[s]) {
            err = "WXR1 model rig count mismatch";
            return false;
        }
    }
    out = {};
    out.frames = wxr.frames;
    out.sides = wxr.sides;
    for (int s = 0; s < out.sides; ++s) {
        out.models[s] = wxr.models[s];
        out.counts[s] = wxr.counts[s];
        std::memcpy(out.basis[s], wxr.basis[s], sizeof(out.basis[s]));
        out.roots[s] = std::move(wxr.roots[s]);
        out.quats[s] = std::move(wxr.quats[s]);
    }
    return true;
}

bool validate_native_clip(const wchar_t* clip_path, int lead, int reply, int lens, std::string& err) {
    const std::filesystem::path clipPath(clip_path);
    if (wuwa_live_wxr1::is_wxr1_file(clipPath)) {
        NativeClipData tmp{};
        return load_wxr1_into_native(clipPath, lead, reply, tmp, err);
    }
    wuwa_live_dance::Clip clip{};
    if (clip.load(clipPath, lead, reply, lens)) return true;
    err = "Clip::load failed";
    return false;
}

bool load_native_clip(const wchar_t* clip_path, int lead, int reply, int lens,
                      NativeClipData& out, std::string& err) {
    const std::filesystem::path clipPath(clip_path);
    if (wuwa_live_wxr1::is_wxr1_file(clipPath)) {
        return load_wxr1_into_native(clipPath, lead, reply, out, err);
    }
    wuwa_live_dance::Clip clip{};
    if (!clip.load(clipPath, lead, reply, lens)) {
        err = "Clip::load failed";
        return false;
    }
    clip.prepare_floor();
    out.frames = clip.frames;
    out.sides = clip.sides();
    for (int s = 0; s < out.sides; ++s) {
        const auto& p = clip.parts[s];
        out.models[s] = s ? clip.reply : clip.lead;
        out.counts[s] = p.count;
        out.basis[s][0] = p.basis.x;
        out.basis[s][1] = p.basis.y;
        out.basis[s][2] = p.basis.z;
        out.basis[s][3] = p.basis.w;
        out.roots[s].resize(size_t(clip.frames) * 3);
        out.quats[s].resize(size_t(clip.frames) * size_t(p.count) * 4);
        const float floor_z = clip.floorShift[s];
        for (int f = 0; f < clip.frames; ++f) {
            const float* src = p.at(f);
            out.roots[s][size_t(f) * 3 + 0] = src[0];
            out.roots[s][size_t(f) * 3 + 1] = src[1];
            out.roots[s][size_t(f) * 3 + 2] = src[2] + floor_z;
            std::memcpy(&out.quats[s][size_t(f) * size_t(p.count) * 4],
                        src + 3, size_t(p.count) * 4 * sizeof(float));
        }
    }
    return true;
}
} // namespace xpbd_io
