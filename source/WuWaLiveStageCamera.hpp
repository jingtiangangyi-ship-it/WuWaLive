#pragma once
// Smart Beat-Synced MMD Stage Director v4 & Native UE4 Optics for 1..6 Actors.
// Major v4 Upgrades:
// 1) Gimbal-Grade Stabilization (Zero Jitter):
//    - Removed high-frequency Hit Shake & harsh FOV twitching; subtle smooth beat breathing only.
//    - Eliminated hard 0.28f lookSide step discontinuity (continuous smoothstep + slow 0.50s lead damping).
//    - Stabilized per-actor standing heights & slow-damped framing distance (0.42s) so kicks/bends never pump zoom.
//    - Exact analytical Critically-Damped 2nd-Order Spring for focus & camera position (filters 60Hz/120Hz async steps!).
// 2) Multi-Actor Stage Intelligence (1 vs 2 Duet vs 3..6 Ensemble):
//    - Sub-Group Two/Trio-Shot framing (MoveSubGroupMid) so 3..6 actors get intimate mid-shots, not only wide vs solo!
//    - Front-Row Occlusion Avoidance: checks teammate body cylinders along camera->face ray & shifts to clear sightline!
//    - True OTS Depth framing: picks best front-side foreground actor to softly frame edge while keeping subject face 100% clear.
//    - Optional Main Center (C-Pos) spotlight bias (Equal / Actor #1..#N) while keeping fair rotation across all teammates.

#include "WuWaLivePoseMath.hpp"
#include "WuWaLiveShotPlan.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace wuwa_live_dance {

// Expanded Large-Stage Camera Controls (real-time, zero rebake)
inline std::atomic<bool>  wideFraming{true};
inline std::atomic<int>   camFramingMode{0};      // 0=原片平视(推荐), 1=强居中保脸, 2=纯原版轨道
inline std::atomic<float> camHeightTrim{0.f};     // -150..+200 cm 机位高度微调
inline std::atomic<float> camZoomScale{1.f};      // 0.40..3.00 景别远近缩放
inline std::atomic<float> camFovOffset{0.f};      // -20..+45 deg added to Track VMD / Stage Director FOV
inline std::atomic<float> camOffsetX{0.f};        // -300..+300 cm screen-right camera shift
inline std::atomic<float> camOffsetY{0.f};        // -300..+300 cm stage-forward camera shift

// Stage MV Director Controls
inline std::atomic<int>  stageDirectorMode{6};    // 0=Off, 1=Fast MV Cuts, 2=Dynamic Orbit, 3=Focus Actor, 4=Cinema, 5=Legacy dolly, 6=MMD
inline std::atomic<int>  stageDirectorStyle{0};   // 0=燃向韩舞(Hype), 1=偶像甜美(Idol), 2=电影氛围(Cinema)
inline std::atomic<int>  stageDirectorPace{0};    // 0=Audio Beat-Sync (auto song curve), 1=Hyper, 2=MV Standard
inline std::atomic<int>  stageDirectorFocus{0};   // 0..5 actor index for Focus Actor mode
inline std::atomic<int>  stageDirectorMainC{-1};  // -1=Equal auto spotlight, 0..5=Bias solo C-pos spotlight toward Actor #k
inline std::atomic<int>  stageFocusFraming{0};    // 0=Half-Body, 1=Close-Up Face/Bust, 2=Full-Body
inline std::atomic<bool> stageDutchRoll{true};    // Dynamic MV camera roll
inline std::atomic<uint32_t> stageManualCutSeq{0};// Increment to force an immediate hard-cut to next move

// Native UE4 Movie Optics (apply across ALL camera modes: Free / Track / Director / POV / Studio)
inline std::atomic<bool>  opticsDofEnabled{false};
inline std::atomic<float> opticsFstop{1.8f};      // 0.9..8.0 (smaller = stronger bokeh)
inline std::atomic<bool>  opticsAutoFocus{true};
inline std::atomic<float> opticsFocusDist{220.f}; // 60..1200 cm manual focus distance
inline std::atomic<float> opticsBloom{0.f};       // 0..2.0 (0 = game default)
inline std::atomic<float> opticsVignette{0.f};    // 0..1.0 (0 = game default)
inline std::atomic<int>   opticsLetterbox{0};     // 0=Off, 1=2.05:1, 2=2.39:1
inline std::atomic<bool>  opticsHideHud{false};
inline std::atomic<float> opticsLiveFocusDist{220.f};
inline std::atomic<float> stageCutFade{0.f};
inline std::atomic<float> stageDefocus{0.f};
inline std::atomic<bool> performanceActive{false};

struct LiveActorFrame {
    wuwa_live_pose::V3 pelvis{};
    wuwa_live_pose::V3 chest{};
    wuwa_live_pose::V3 head{};
    wuwa_live_pose::V3 leftHand{};
    wuwa_live_pose::V3 rightHand{};
    float feetZ{};
    wuwa_live_pose::V3 stageFront{1.f, 0.f, 0.f};
    wuwa_live_pose::V3 stageRight{0.f, 1.f, 0.f};
    wuwa_live_pose::V3 liveFront{1.f, 0.f, 0.f};
};

inline void reset_stage_camera_framing() noexcept {
    camZoomScale.store(1.f);
    camHeightTrim.store(0.f);
    camFovOffset.store(0.f);
    camOffsetX.store(0.f);
    camOffsetY.store(0.f);
    camFramingMode.store(0);
    wideFraming.store(true);
}

inline void apply_optics_preset(int preset) noexcept {
    if (preset == 0) {
        opticsDofEnabled.store(false);
        opticsFstop.store(1.8f);
        opticsBloom.store(0.f);
        opticsVignette.store(0.f);
        opticsLetterbox.store(0);
    } else if (preset == 1) {
        opticsDofEnabled.store(true);
        opticsFstop.store(2.0f);
        opticsAutoFocus.store(true);
        opticsBloom.store(0.65f);
        opticsVignette.store(0.22f);
        opticsLetterbox.store(1);
    } else if (preset == 2) {
        opticsDofEnabled.store(true);
        opticsFstop.store(1.35f);
        opticsAutoFocus.store(true);
        opticsBloom.store(0.85f);
        opticsVignette.store(0.42f);
        opticsLetterbox.store(2);
    }
}

inline bool stage_optics_any_postprocess() noexcept {
    return opticsDofEnabled.load() || opticsBloom.load() > 0.005f || opticsVignette.load() > 0.005f;
}

inline bool stage_camera_customized() noexcept {
    return stageDirectorMode.load() != 0 || stage_optics_any_postprocess() ||
           opticsLetterbox.load() != 0 || opticsHideHud.load() ||
           std::abs(camZoomScale.load() - 1.f) > 0.01f ||
           std::abs(camHeightTrim.load()) > 0.5f ||
           std::abs(camFovOffset.load()) > 0.5f ||
           std::abs(camOffsetX.load()) > 0.5f ||
           std::abs(camOffsetY.load()) > 0.5f;
}

class StageDirector {
    enum MoveId : int {
        MoveCenterCrashIn = 0,  // 0: 正中爆发推全员
        MoveBustCrashZoom,      // 1: C位胸像长焦急推 + 平滑三分法留白
        MoveFaceTelephoto,      // 2: 30° 超长焦电影眼神特写
        MoveWideHeroLow,        // 3: 76° 大广角近身低仰冲击 (安全>=92cm)
        MoveTiltUpReveal,       // 4: 招牌脚部->正脸高速垂直扫身
        MoveWhipPanCut,         // 5: 0.16s 极速甩镜转场急停
        MoveStaccatoTriple,     // 6: 高潮三连拍递进逼近 / 三人极速闪切
        MoveOtsDepth,           // 7: 多人长焦过肩纵深虚化 (智能选前景肩)
        MoveHighOrbit220,       // 8: 副歌高能 210° 大弧绕背杀回正脸
        MoveHighDiagonalDive,   // 9: 高位斜切俯冲压镜
        MoveWhipPullReveal,     // 10: 近景爆发急拉展开大舞台
        MoveActorHalfArcL,      // 11: 左 3/4 活跃演员动感弧扫
        MoveActorHalfArcR,      // 12: 右 3/4 活跃演员动感弧扫
        MoveWideWhipSweep,      // 13: 全员宽幅正半球高速横扫
        MoveLineupGlide,        // 14: 多人顺次扫人平推
        MoveDollyZoomPunch,     // 15: 希区柯克变焦冲击 (背景剧烈压缩/扩张)
        MoveSoftGlidingBust,    // 16: 舒缓温柔推脸 (主歌/偶像风)
        MoveOverheadSpin,       // 17: 高位短暂旋扫
        MoveSubGroupMid,        // 18: 多人双人/三人小分队互动中景 (2人贴身互动 / 3..6人局部同框)
        MoveCount = 19
    };

    enum class ShotGroup : uint8_t { Group, SubGroup, SoloClose, SoloMid, Specialty };

    // Exact analytical critically-damped spring for 3D vectors (C1 continuous, zero overshoot, kills micro-jitter!)
    struct SpringV3 {
        wuwa_live_pose::V3 pos{};
        wuwa_live_pose::V3 vel{};
        bool init{};

        void snap(const wuwa_live_pose::V3& target) noexcept {
            pos = target;
            vel = {0.f, 0.f, 0.f};
            init = true;
        }
        void reset() noexcept { init = false; vel = {0.f, 0.f, 0.f}; }
        wuwa_live_pose::V3 step(const wuwa_live_pose::V3& target, float dt, float omega) noexcept {
            if (!init || dt <= 0.f) { snap(target); return pos; }
            const float cdt = std::clamp(dt, 0.0005f, 0.08f);
            const float e = std::exp(-omega * cdt);
            const wuwa_live_pose::V3 diff = pos - target;
            const wuwa_live_pose::V3 c2 = vel + diff * omega;
            pos = target + (diff + c2 * cdt) * e;
            vel = (vel - c2 * (omega * cdt)) * e;
            return pos;
        }
    };

    struct SongProfile {
        const char* sourcePtr{};
        size_t sourceBytes{};
        int sampleRate{};
        std::vector<float> energy50ms;
        std::vector<float> smooth2s;
        float p25{0.05f}, p75{0.18f};
        bool valid{};

        void analyze(const char* pcmBytes, size_t bytes, int rate) noexcept {
            if (pcmBytes == sourcePtr && bytes == sourceBytes && rate == sampleRate) return;
            sourcePtr = pcmBytes;
            sourceBytes = bytes;
            sampleRate = rate;
            energy50ms.clear();
            smooth2s.clear();
            valid = false;
            if (!pcmBytes || bytes < 8192 || rate < 8000) return;

            const size_t totalFrames = bytes / 4;
            const auto* samples = reinterpret_cast<const int16_t*>(pcmBytes);
            const size_t binFrames = (std::max)(size_t{200}, size_t(rate) / 20);
            const size_t numBins = (std::min)(size_t{24000}, totalFrames / binFrames);
            if (numBins < 8) return;

            energy50ms.resize(numBins);
            const size_t stride = (std::max)(size_t{1}, binFrames / 32);
            for (size_t b = 0; b < numBins; ++b) {
                const size_t start = b * binFrames;
                const size_t end = (std::min)(totalFrames, start + binFrames);
                double acc = 0.0;
                size_t cnt = 0;
                for (size_t i = start; i < end; i += stride) {
                    const float m = 0.5f * (float(samples[i * 2]) + float(samples[i * 2 + 1])) * (1.f / 32768.f);
                    acc += double(m) * double(m);
                    ++cnt;
                }
                energy50ms[b] = cnt > 0 ? float(std::sqrt(acc / double(cnt))) : 0.f;
            }

            smooth2s.resize(numBins);
            double run = 0.0;
            constexpr int halfW = 20;
            int lo = 0, hi = 0;
            for (int i = 0; i < int(numBins); ++i) {
                const int wantLo = (std::max)(0, i - halfW);
                const int wantHi = (std::min)(int(numBins), i + halfW + 1);
                while (hi < wantHi) run += energy50ms[hi++];
                while (lo < wantLo) run -= energy50ms[lo++];
                smooth2s[i] = float(run / double((std::max)(1, hi - lo)));
            }

            std::vector<float> sorted;
            sorted.reserve(numBins);
            for (float v : smooth2s) if (v > 0.008f) sorted.push_back(v);
            if (sorted.size() >= 8) {
                std::sort(sorted.begin(), sorted.end());
                p25 = sorted[sorted.size() * 25 / 100];
                p75 = (std::max)(p25 + 0.015f, sorted[sorted.size() * 75 / 100]);
            }
            valid = true;
        }

        float section_intensity(float tSec) const noexcept {
            if (!valid || smooth2s.empty()) return 0.55f;
            const int idx = std::clamp(int(tSec * 20.f), 0, int(smooth2s.size()) - 1);
            return std::clamp((smooth2s[idx] - p25) / (std::max)(0.015f, p75 - p25), 0.f, 1.f);
        }

        bool beat_at(float tSec, float& outStrength, bool& outHeavy) const noexcept {
            outStrength = 0.f;
            outHeavy = false;
            if (!valid || energy50ms.size() < 12) return false;
            const int idx = std::clamp(int(tSec * 20.f), 1, int(energy50ms.size()) - 1);
            const float eNow = energy50ms[idx];
            const float ePrev = energy50ms[idx - 1];
            const int lo = (std::max)(0, idx - 9);
            float avg = 0.f;
            for (int k = lo; k < idx; ++k) avg += energy50ms[k];
            avg /= float((std::max)(1, idx - lo));
            if (avg < 0.012f || eNow < 0.040f) return false;
            const float ratio = eNow / (std::max)(0.01f, avg);
            const float flux = (eNow - ePrev) / (std::max)(0.01f, avg);
            if (ratio > 1.32f && flux > 0.20f) {
                outStrength = std::clamp((ratio - 1.20f) * 1.15f, 0.25f, 1.0f);
                outHeavy = (ratio > 1.62f && eNow > p75 * 0.90f);
                return true;
            }
            return false;
        }
    };

    SongProfile song_{};
    uint64_t gen_{0};
    double lastClock_{0.0};
    double shotElapsed_{0.0};
    size_t lastCue_{};
    struct MmdFrame {
        wuwa_live_pose::V3 focus{};
        float az{},el{},roll{},fov{},dist{};
    } mvLast_,mvFrom_;
    bool mvBlend_{};
    float lastPlanTime_{-1},planBias_{},priorBias_{};
    float filmFrom_{},filmTo_{},filmNear_{},filmNext_{},filmFocus_{};
    int filmActor_{};
    int filmShot_{};
    double shotBudget_{1.8};
    double orbitTime_{0.0};
    int lastMode_{0};
    uint32_t lastManualCut_{0};
    uint32_t rng_{0x9e3779b9u};

    int currentMove_{MoveCenterCrashIn};
    std::array<int, 3> recentMoves_{-1, -1, -1};
    ShotGroup lastGroup_{ShotGroup::Specialty};
    int currentActor_{0};
    int otsFgActor_{1};
    std::array<int, 3> subGroupIds_{0, 1, 0};
    int subGroupCount_{2};
    float shotAzBiasDeg_{0.f}; // Per-shot occlusion-avoidance azimuth offset (locked per cut so camera never hunts!)
    int staccatoStep_{0};
    std::array<int, 3> staccatoActors_{0, 0, 0};
    bool staccatoMulti_{false};
    float moveDirSign_{1.f};

    // Per-actor motion energy, fair rotation & STABLE standing height (eliminates kick/crouch zoom pumping!)
    std::array<wuwa_live_pose::V3, 6> prevChest_{};
    std::array<wuwa_live_pose::V3, 6> prevLHand_{};
    std::array<wuwa_live_pose::V3, 6> prevRHand_{};
    std::array<bool, 6> hasPrevActor_{};
    std::array<float, 6> actorEnergy_{};
    std::array<float, 6> stableHeight_{162.f, 162.f, 162.f, 162.f, 162.f, 162.f};
    std::array<bool, 6> hasStableHeight_{};
    std::array<double, 6> sinceFeatured_{};

    // Gimbal-grade stabilization state (Zero Jitter!)
    float beatKick_{0.f};
    double lastBeatPunch_{0.0};
    float smoothDist_{240.f};
    bool hasSmoothDist_{false};
    float smoothLeadX_{0.f};
    float smoothFloorZ_{0.f};
    bool hasSmoothFloor_{false};
    SpringV3 focusSpring_{};
    SpringV3 camSpring_{};

    uint32_t next_rand() noexcept {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return rng_;
    }
    float rand01() noexcept { return float(next_rand() & 0xFFFFu) * (1.f / 65536.f); }

    static float smoothstep01(float x) noexcept {
        x = std::clamp(x, 0.f, 1.f);
        return x * x * (3.f - 2.f * x);
    }
    static float ease_out_cubic(float u) noexcept {
        u = std::clamp(u, 0.f, 1.f);
        const float v = 1.f - u;
        return 1.f - v * v * v;
    }
    static float ease_out_quart(float u) noexcept {
        u = std::clamp(u, 0.f, 1.f);
        const float v = 1.f - u;
        return 1.f - v * v * v * v;
    }
    static float ease_in_out_cubic(float u) noexcept {
        u = std::clamp(u, 0.f, 1.f);
        return u < 0.5f ? (4.f * u * u * u) : (1.f - 4.f * (1.f - u) * (1.f - u) * (1.f - u));
    }

    static ShotGroup move_group(int m) noexcept {
        switch (m) {
        case MoveCenterCrashIn:
        case MoveHighDiagonalDive:
        case MoveWhipPullReveal:
        case MoveWideWhipSweep:
        case MoveOverheadSpin:
            return ShotGroup::Group;
        case MoveSubGroupMid:
            return ShotGroup::SubGroup;
        case MoveBustCrashZoom:
        case MoveFaceTelephoto:
        case MoveSoftGlidingBust:
            return ShotGroup::SoloClose;
        case MoveActorHalfArcL:
        case MoveActorHalfArcR:
        case MoveWideHeroLow:
            return ShotGroup::SoloMid;
        default:
            return ShotGroup::Specialty;
        }
    }

    // Evaluates occlusion penalty along horizontal ray from subject toward camera at azimuth `azDeg`.
    // Returns 0.0 when sightline is 100% clear of all teammates; >0 when a front-row teammate blocks the face!
    static float ray_occlusion_cost(const LiveActorFrame* actors, int n, int subjectIdx,
                                    const wuwa_live_pose::V3& stFront, const wuwa_live_pose::V3& scrRight,
                                    float azDeg, float approxDist) noexcept {
        using namespace wuwa_live_pose;
        if (n <= 1) return 0.f;
        const float rad = azDeg * 0.017453292519943295f;
        const V3 ray = unit(stFront * std::cos(rad) + scrRight * std::sin(rad));
        const V3 subj = actors[subjectIdx].chest;
        float cost = 0.f;
        for (int i = 0; i < n; ++i) {
            if (i == subjectIdx) continue;
            V3 rel = actors[i].chest - subj;
            rel.z = 0.f;
            const float along = dot(rel, ray);
            // Only teammates standing BETWEEN subject and camera (in front of subject!) can block the lens
            if (along <= 14.f || along >= approxDist + 30.f) continue;
            const V3 perp = rel - ray * along;
            const float lateral = length(perp);
            // Teammate torso/shoulder corridor radius ~36cm (plus slight clearance margin)
            constexpr float blockRadius = 42.f;
            if (lateral < blockRadius) {
                const float pen = (blockRadius - lateral) / blockRadius;
                cost += pen * pen * 3.0f;
            }
        }
        return cost;
    }

    // Finds closest clear azimuth offset within [-54, +54] deg so front-row actors NEVER block a back-row solo shot!
    static float find_clear_az_bias(const LiveActorFrame* actors, int n, int subjectIdx,
                                    const wuwa_live_pose::V3& stFront, const wuwa_live_pose::V3& scrRight,
                                    float nominalAzDeg, float approxDist) noexcept {
        if (n <= 1) return 0.f;
        const float baseCost = ray_occlusion_cost(actors, n, subjectIdx, stFront, scrRight, nominalAzDeg, approxDist);
        if (baseCost < 0.08f) return 0.f; // Already completely clear!
        float bestOffset = 0.f;
        float bestScore = baseCost;
        for (int step = 1; step <= 6; ++step) {
            for (float sgn : {-1.f, 1.f}) {
                const float off = sgn * float(step) * 10.f;
                const float candAz = std::clamp(nominalAzDeg + off, -66.f, 66.f);
                const float c = ray_occlusion_cost(actors, n, subjectIdx, stFront, scrRight, candAz, approxDist)
                              + std::abs(off) * 0.0035f; // Prefer smallest detour that clears the blockage
                if (c < bestScore) {
                    bestScore = c;
                    bestOffset = candAz - nominalAzDeg;
                }
            }
        }
        return bestOffset;
    }

    // Picks best foreground shoulder teammate for OTS Depth shot (standing in front & slightly aside of subject!).
    static int pick_best_ots_foreground(const LiveActorFrame* actors, int n, int subjectIdx,
                                        const wuwa_live_pose::V3& stFront, const wuwa_live_pose::V3& scrRight) noexcept {
        using namespace wuwa_live_pose;
        if (n <= 1) return 0;
        int best = (subjectIdx + 1) % n;
        float bestScore = -1e9f;
        for (int i = 0; i < n; ++i) {
            if (i == subjectIdx) continue;
            V3 d = actors[i].chest - actors[subjectIdx].chest; d.z = 0.f;
            const float dist = length(d);
            if (dist < 30.f || dist > 420.f) continue;
            const float fwd = dot(d, stFront);   // positive = teammate is in front of subject (ideal OTS foreground!)
            const float lat = std::abs(dot(d, scrRight));
            // Ideal OTS pair: teammate 40..220 cm away, slightly forward & off-center
            float score = fwd * 0.015f - std::abs(dist - 125.f) * 0.008f + std::min(lat, 110.f) * 0.005f;
            if (score > bestScore) { bestScore = score; best = i; }
        }
        return best;
    }

    // Picks 2 (duet / 3-4 actors) or 2..3 (5-6 actors) nearest neighbors around anchor for intimate Sub-Group Mid Shot!
    void pick_subgroup_members(const LiveActorFrame* actors, int n, int anchor) noexcept {
        using namespace wuwa_live_pose;
        subGroupIds_[0] = anchor;
        if (n <= 1) { subGroupCount_ = 1; return; }
        std::array<std::pair<float, int>, 6> dists{};
        int m = 0;
        for (int i = 0; i < n; ++i) {
            if (i == anchor) continue;
            V3 d = actors[i].chest - actors[anchor].chest; d.z = 0.f;
            dists[m++] = {length(d), i};
        }
        std::sort(dists.begin(), dists.begin() + m, [](auto& a, auto& b) { return a.first < b.first; });
        subGroupIds_[1] = dists[0].second;
        if (n >= 5 && m >= 2 && dists[1].first < 240.f && rand01() < 0.45f) {
            subGroupIds_[2] = dists[1].second;
            subGroupCount_ = 3;
        } else {
            subGroupCount_ = 2;
        }
    }

    // Picks spotlight actor: honors optional Main C-Pos preference (~45% bias) + action energy + fair teammate rotation!
    int pick_highlight_actor(int n, int avoidActor = -1) noexcept {
        if (n <= 1) return 0;
        const int mainC = stageDirectorMainC.load();
        // If user pinned a Main C actor and they weren't JUST featured, give strong ~45% spotlight bias
        if (mainC >= 0 && mainC < n && mainC != avoidActor && rand01() < 0.45f) {
            return mainC;
        }
        float maxE = 15.f;
        for (int i = 0; i < n; ++i) maxE = (std::max)(maxE, actorEnergy_[i]);
        int best = 0;
        float bestScore = -1e9f;
        for (int i = 0; i < n; ++i) {
            const float eNorm = actorEnergy_[i] / maxE;
            const float fair = std::clamp(float(sinceFeatured_[i]) / 5.5f, 0.f, 1.6f);
            float score = eNorm * 0.60f + fair * 0.72f + rand01() * 0.28f;
            if (mainC == i) score += 0.35f;
            if (i == avoidActor) score -= 0.95f;
            if (score > bestScore) { bestScore = score; best = i; }
        }
        return best;
    }

    int pick_next_move(int style, float intensity, int n, bool heavyBeat) noexcept {
        float w[MoveCount]{};
        const bool isDuet  = (n == 2);
        const bool isTroupe = (n >= 3);
        const bool multi   = (n >= 2);
        const bool chorus  = intensity >= 0.60f || heavyBeat;
        const bool verse   = intensity <= 0.36f && !heavyBeat;

        // Distinct director grammar for Solo (1), Duet (2), and Ensemble Troupe (3..6)!
        if (style == 0) {
            // Hype K-Pop
            w[MoveCenterCrashIn]    = chorus ? 1.8f : 1.2f;
            w[MoveBustCrashZoom]    = 2.1f;
            w[MoveFaceTelephoto]    = verse ? 1.8f : 0.9f;
            w[MoveWideHeroLow]      = chorus ? 2.2f : 1.0f;
            w[MoveTiltUpReveal]     = chorus ? 2.1f : 1.3f;
            w[MoveWhipPanCut]       = chorus ? 2.0f : 0.9f;
            w[MoveStaccatoTriple]   = chorus ? (isTroupe ? 3.0f : 2.4f) : 0.35f;
            w[MoveOtsDepth]         = isDuet ? 2.7f : (isTroupe ? (verse ? 2.1f : 1.3f) : 0.f);
            w[MoveHighOrbit220]     = chorus ? 2.0f : 0.5f;
            w[MoveHighDiagonalDive] = isTroupe ? 1.9f : 1.2f;
            w[MoveWhipPullReveal]   = multi ? (chorus ? 2.2f : 1.2f) : 1.5f;
            w[MoveActorHalfArcL]    = 1.4f;
            w[MoveActorHalfArcR]    = 1.4f;
            w[MoveWideWhipSweep]    = isTroupe ? (chorus ? 2.2f : 1.1f) : 1.0f;
            w[MoveLineupGlide]      = isTroupe ? 2.2f : (isDuet ? 1.1f : 0.f);
            w[MoveDollyZoomPunch]   = chorus ? 2.1f : 0.6f;
            w[MoveSoftGlidingBust]  = verse ? 1.6f : 0.2f;
            w[MoveOverheadSpin]     = (chorus && multi) ? 1.4f : 0.3f;
            w[MoveSubGroupMid]      = isTroupe ? 2.8f : (isDuet ? 2.9f : 0.f);
        } else if (style == 1) {
            // Sweet Idol
            w[MoveCenterCrashIn]    = 1.6f;
            w[MoveBustCrashZoom]    = 2.2f;
            w[MoveFaceTelephoto]    = 2.4f;
            w[MoveWideHeroLow]      = chorus ? 0.9f : 0.25f;
            w[MoveTiltUpReveal]     = 1.6f;
            w[MoveWhipPanCut]       = chorus ? 1.0f : 0.3f;
            w[MoveStaccatoTriple]   = chorus ? 1.9f : 0.25f;
            w[MoveOtsDepth]         = isDuet ? 2.6f : (isTroupe ? 2.0f : 0.f);
            w[MoveHighOrbit220]     = chorus ? 1.4f : 0.4f;
            w[MoveHighDiagonalDive] = isTroupe ? 1.7f : 1.1f;
            w[MoveWhipPullReveal]   = 1.7f;
            w[MoveActorHalfArcL]    = 1.9f;
            w[MoveActorHalfArcR]    = 1.9f;
            w[MoveWideWhipSweep]    = isTroupe ? 2.0f : 1.1f;
            w[MoveLineupGlide]      = isTroupe ? 2.6f : (isDuet ? 1.3f : 0.f);
            w[MoveDollyZoomPunch]   = chorus ? 1.0f : 0.3f;
            w[MoveSoftGlidingBust]  = 2.4f;
            w[MoveOverheadSpin]     = (chorus && multi) ? 1.0f : 0.2f;
            w[MoveSubGroupMid]      = isTroupe ? 3.1f : (isDuet ? 3.2f : 0.f);
        } else {
            // Cinema Mood
            w[MoveCenterCrashIn]    = 1.1f;
            w[MoveBustCrashZoom]    = 1.5f;
            w[MoveFaceTelephoto]    = 2.9f;
            w[MoveWideHeroLow]      = chorus ? 1.2f : 0.45f;
            w[MoveTiltUpReveal]     = 1.8f;
            w[MoveWhipPanCut]       = 0.2f;
            w[MoveStaccatoTriple]   = chorus ? 0.8f : 0.1f;
            w[MoveOtsDepth]         = isDuet ? 3.6f : (isTroupe ? 3.2f : 0.f);
            w[MoveHighOrbit220]     = chorus ? 1.7f : 0.8f;
            w[MoveHighDiagonalDive] = 2.0f;
            w[MoveWhipPullReveal]   = 1.6f;
            w[MoveActorHalfArcL]    = 1.6f;
            w[MoveActorHalfArcR]    = 1.6f;
            w[MoveWideWhipSweep]    = 1.2f;
            w[MoveLineupGlide]      = isTroupe ? 2.3f : (isDuet ? 1.2f : 0.f);
            w[MoveDollyZoomPunch]   = chorus ? 2.2f : 1.1f;
            w[MoveSoftGlidingBust]  = 2.8f;
            w[MoveOverheadSpin]     = 0.8f;
            w[MoveSubGroupMid]      = isTroupe ? 3.0f : (isDuet ? 3.4f : 0.f);
        }

        // Strict anti-repetition: zero out last 3 moves and reduce back-to-back same shot group!
        for (int r : recentMoves_) if (r >= 0 && r < MoveCount) w[r] = 0.f;
        for (int i = 0; i < MoveCount; ++i) {
            if (move_group(i) == lastGroup_) w[i] *= 0.25f;
        }

        float total = 0.f;
        for (float v : w) total += v;
        if (total <= 1e-4f) return (currentMove_ + 1) % MoveCount;
        float pick = rand01() * total;
        for (int i = 0; i < MoveCount; ++i) {
            pick -= w[i];
            if (pick <= 0.f) return i;
        }
        return MoveBustCrashZoom;
    }

    void begin_move(int move, const LiveActorFrame* actors, int n,
                    const wuwa_live_pose::V3& stFront, const wuwa_live_pose::V3& scrRight,
                    int style, int pace, float intensity) noexcept {
        recentMoves_[2] = recentMoves_[1];
        recentMoves_[1] = recentMoves_[0];
        recentMoves_[0] = move;
        currentMove_ = move;
        lastGroup_ = move_group(move);
        moveDirSign_ = -moveDirSign_;
        shotElapsed_ = 0.0;
        // 0ms instant snap on hard-cut -> crisp editorial cut, zero sluggish drift-in!
        focusSpring_.reset();
        camSpring_.reset();
        hasSmoothDist_ = false;
        smoothLeadX_ = 0.f;
        shotAzBiasDeg_ = 0.f;

        const int prevActor = currentActor_;
        currentActor_ = pick_highlight_actor(n, prevActor);
        sinceFeatured_[currentActor_] = 0.0;

        if (move == MoveOtsDepth && n >= 2) {
            otsFgActor_ = pick_best_ots_foreground(actors, n, currentActor_, stFront, scrRight);
        }
        if (move == MoveSubGroupMid && n >= 2) {
            pick_subgroup_members(actors, n, currentActor_);
            for (int k = 0; k < subGroupCount_; ++k) sinceFeatured_[subGroupIds_[k]] = 0.0;
        }
        if (move == MoveStaccatoTriple) {
            staccatoStep_ = 0;
            staccatoMulti_ = (n >= 3) && (rand01() < 0.60f);
            staccatoActors_[0] = currentActor_;
            if (staccatoMulti_) {
                staccatoActors_[1] = pick_highlight_actor(n, staccatoActors_[0]);
                staccatoActors_[2] = pick_highlight_actor(n, staccatoActors_[1]);
                for (int a : staccatoActors_) sinceFeatured_[a] = 0.0;
            } else {
                staccatoActors_[1] = staccatoActors_[2] = currentActor_;
            }
        }

        // Compute one clean occlusion-avoidance azimuth offset using the move's TRUE start & mid azimuths!
        const auto grp = move_group(move);
        if (n >= 2 && (grp == ShotGroup::SoloClose || grp == ShotGroup::SoloMid ||
                       move == MoveTiltUpReveal || move == MoveDollyZoomPunch || move == MoveWhipPanCut)) {
            float startAz = 0.f;
            if (move == MoveBustCrashZoom)        startAz = -26.f * moveDirSign_;
            else if (move == MoveFaceTelephoto)   startAz = -14.f * moveDirSign_;
            else if (move == MoveSoftGlidingBust) startAz = -16.f * moveDirSign_;
            else if (move == MoveWideHeroLow)     startAz =  22.f * moveDirSign_;
            else if (move == MoveTiltUpReveal)    startAz =  12.f * moveDirSign_;
            else if (move == MoveDollyZoomPunch)  startAz =  -8.f * moveDirSign_;
            else if (move == MoveWhipPanCut)      startAz =  66.f * moveDirSign_;
            else if (move == MoveActorHalfArcL)   startAz = -40.f;
            else if (move == MoveActorHalfArcR)   startAz =  40.f;
            shotAzBiasDeg_ = find_clear_az_bias(actors, n, currentActor_, stFront, scrRight, startAz, 240.f);
        }

        // Dynamic hold budget driven by Pace + Song Section Intensity + Move Type
        double baseDur = 1.95;
        if (pace == 1) {
            baseDur = 1.30; // Hyper
        } else if (pace == 2) {
            baseDur = 2.20; // Standard MV
        } else {
            // Beat-Sync auto-adapts: Verse (2.6s) -> Pre-Chorus (1.9s) -> Chorus/Drop (1.35s)
            const double hi = (style == 2) ? 2.20 : 1.38;
            const double lo = (style == 2) ? 3.30 : 2.60;
            baseDur = lo + (hi - lo) * double(intensity);
        }
        if (move == MoveStaccatoTriple) baseDur = (pace == 1 ? 1.32 : 1.50);
        else if (move == MoveHighOrbit220) baseDur = (std::max)(baseDur, 2.45);
        else if (move == MoveLineupGlide) baseDur = (std::max)(baseDur, 2.20);
        else if (move == MoveSubGroupMid) baseDur = (std::max)(baseDur, 1.85);
        else if (move == MoveTiltUpReveal) baseDur = std::clamp(baseDur, 1.45, 2.10);
        shotBudget_ = baseDur;
    }

public:
    void reset() noexcept {
        gen_ = 0;
        lastClock_ = 0.0;
        shotElapsed_ = 0.0;
        shotBudget_ = 1.9;
        orbitTime_ = 0.0;
        lastMode_ = 0;
        currentMove_ = MoveCenterCrashIn;
        recentMoves_ = {-1, -1, -1};
        lastGroup_ = ShotGroup::Specialty;
        currentActor_ = 0;
        otsFgActor_ = 1;
        subGroupIds_ = {0, 1, 0};
        subGroupCount_ = 2;
        shotAzBiasDeg_ = 0.f;
        staccatoStep_ = 0;
        beatKick_ = 0.f;
        lastBeatPunch_ = 0.0;
        hasPrevActor_.fill(false);
        actorEnergy_.fill(0.f);
        hasStableHeight_.fill(false);
        stableHeight_.fill(162.f);
        sinceFeatured_.fill(3.0);
        hasSmoothDist_ = false;
        smoothLeadX_ = 0.f;
        hasSmoothFloor_ = false;
        focusSpring_.reset();
        camSpring_.reset();
        stageCutFade.store(0.f);stageDefocus.store(0.f);
    }

    // Evaluates Gimbal-Stabilized Smart MMD Stage Director v4 in UE world space.
    // out7: [x, y, z, pitch_deg, yaw_deg, roll_deg, hfov_deg]
    void evaluate(uint64_t generation, double nowSec, bool paused,
                  const LiveActorFrame* actors, int count, float aspect,
                  const char* pcmData, size_t pcmBytes, int pcmRate, float musicTimeSec,
                  float* out7, bool& outCut, float& outFocusDist,
                  const cinematography::Plan* plan=nullptr, const cinematography::MmdSequence* mv=nullptr) noexcept {
        using namespace wuwa_live_pose;
        outCut = false;
        stageCutFade.store(0.f);stageDefocus.store(0.f);
        const int mode  = std::clamp(stageDirectorMode.load(), 1, 6);
        const int style = std::clamp(stageDirectorStyle.load(), 0, 2);
        const int pace  = std::clamp(stageDirectorPace.load(), 0, 2);
        const int n     = std::clamp(count, 1, 6);
        const int bars=opticsLetterbox.load();
        const float asp = (std::max)(std::clamp(aspect,1.f,3.f),bars==2?2.39f:bars==1?2.05f:1.f);

        const bool mmd=mode==6&&mv&&!mv->cues.empty();
        const bool planned=mmd||(mode==4&&plan&&!plan->cues.empty());
        if(!planned)song_.analyze(pcmData, pcmBytes, pcmRate);
        const float intensity = song_.section_intensity(musicTimeSec);

        // Fixed stage front anchor from Actor #1's true anatomical front
        V3 stFront = actors[0].stageFront; stFront.z = 0.f;
        stFront = length(stFront) > 1e-4f ? unit(stFront) : V3{1.f, 0.f, 0.f};
        V3 scrRight = cross(V3{0.f, 0.f, 1.f}, stFront * -1.f); scrRight.z = 0.f;
        scrRight = length(scrRight) > 1e-4f ? unit(scrRight) : V3{0.f, -1.f, 0.f};

        double dt = 0.0;
        const uint32_t manualSeq = stageManualCutSeq.load();
        bool forceCut = false;
        if (gen_ != generation || lastMode_ != mode || lastClock_ <= 0.0) {
            gen_ = generation;
            lastMode_ = mode;lastPlanTime_=-1;planBias_=0;
            lastClock_ = nowSec;
            lastManualCut_ = manualSeq;
            rng_ = uint32_t(generation ^ 0x9e3779b9u) | 1u;
            orbitTime_ = 0.0;
            filmFrom_=filmTo_=filmNear_=filmNext_=filmFocus_=0;filmShot_=filmActor_=0;
            beatKick_ = 0.f;
            lastBeatPunch_ = nowSec;
            hasPrevActor_.fill(false);
            actorEnergy_.fill(0.f);
            hasStableHeight_.fill(false);
            stableHeight_.fill(162.f);
            sinceFeatured_.fill(3.0);
            recentMoves_ = {-1, -1, -1};
            lastGroup_ = ShotGroup::Specialty;
            hasSmoothFloor_ = false;
            begin_move(n == 2 ? MoveSubGroupMid : MoveCenterCrashIn, actors, n, stFront, scrRight, style, pace, intensity);
            outCut = true;
        } else {
            dt = std::clamp(nowSec - lastClock_, 0.0, 0.12);
            lastClock_ = nowSec;
            if (!paused) {
                shotElapsed_ += dt;
                orbitTime_ += dt;
                for (int i = 0; i < n; ++i) sinceFeatured_[i] += dt;
            }
            if (manualSeq != lastManualCut_) {
                lastManualCut_ = manualSeq;
                forceCut = true;
            }
        }

        // Update stable standing heights (slow upper-envelope tracker so kicks/bends NEVER pump camera zoom!)
        // and per-actor motion energy (chest + hands speed)
        for (int i = 0; i < n; ++i) {
            const float instH = std::clamp(actors[i].head.z - actors[i].feetZ + 18.f, 120.f, 205.f);
            if (!hasStableHeight_[i]) {
                stableHeight_[i] = instH;
                hasStableHeight_[i] = true;
            } else if (dt > 0.0) {
                // Fast rise if standing taller, very slow decay so momentary crouch/kick doesn't shrink framing
                const double tauH = (instH > stableHeight_[i]) ? 0.60 : 3.50;
                stableHeight_[i] += (instH - stableHeight_[i]) * float(1.0 - std::exp(-dt / tauH));
            }
            if (dt > 1e-4 && hasPrevActor_[i]) {
                const float invDt = float(1.0 / dt);
                const float alpha = float(1.0 - std::exp(-dt / 0.28));
                const float vChest = length(actors[i].chest - prevChest_[i]) * invDt;
                const float vLH = length(actors[i].leftHand - prevLHand_[i]) * invDt;
                const float vRH = length(actors[i].rightHand - prevRHand_[i]) * invDt;
                const float inst = std::clamp(vChest * 1.0f + (vLH + vRH) * 0.45f, 0.f, 450.f);
                actorEnergy_[i] += (inst - actorEnergy_[i]) * alpha;
            }
            prevChest_[i] = actors[i].chest;
            prevLHand_[i] = actors[i].leftHand;
            prevRHand_[i] = actors[i].rightHand;
            hasPrevActor_[i] = true;
        }

        // Smooth stage floorZ so single-frame jumps never bump the floor safety clamp
        float rawFloorZ = actors[0].feetZ;
        float topZ = actors[0].head.z + 18.f;
        V3 liveCenter{};
        for (int i = 0; i < n; ++i) {
            rawFloorZ = (std::min)(rawFloorZ, actors[i].feetZ);
            topZ = (std::max)(topZ, actors[i].head.z + 18.f);
            liveCenter = liveCenter + (actors[i].chest * 0.55f + actors[i].pelvis * 0.45f);
        }
        liveCenter = liveCenter * (1.f / float(n));
        if (!hasSmoothFloor_) {
            smoothFloorZ_ = rawFloorZ;
            hasSmoothFloor_ = true;
        } else if (dt > 0.0) {
            const double tauF = (rawFloorZ < smoothFloorZ_) ? 0.15 : 0.80;
            smoothFloorZ_ += (rawFloorZ - smoothFloorZ_) * float(1.0 - std::exp(-dt / tauF));
        }
        const float floorZ = smoothFloorZ_;

        // Left-to-right sorting for Lineup Glide
        std::array<int, 6> order{0, 1, 2, 3, 4, 5};
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                if (dot(actors[order[j]].chest - liveCenter, scrRight) < dot(actors[order[i]].chest - liveCenter, scrRight))
                    std::swap(order[i], order[j]);
            }
        }

        // Beat detection: drives crisp beat-synced cuts + GENTLE non-jittery FOV breath on heavy hits!
        float beatStr = 0.f;
        bool heavyBeat = false;
        const bool audioBeat = !paused && song_.beat_at(musicTimeSec, beatStr, heavyBeat);
        if (heavyBeat && (nowSec - lastBeatPunch_) > 0.55) {
            beatKick_ = (std::max)(beatKick_, beatStr);
            lastBeatPunch_ = nowSec;
        }
        if (dt > 0.0) beatKick_ *= float(std::exp(-dt / 0.22));

        // Cut trigger logic for Mode 1 (Fast MV Cuts)
        if (mode == 1) {
            const double minHold = (currentMove_ == MoveStaccatoTriple)
                ? shotBudget_
                : ((pace == 0) ? (style == 2 ? 1.55 : (1.20 - 0.30 * double(intensity))) : (pace == 1 ? 0.90 : 1.60));
            const bool triggerCut = forceCut || (!paused && (
                (pace == 0 && audioBeat && shotElapsed_ >= minHold) ||
                (shotElapsed_ >= shotBudget_)));
            if (triggerCut) {
                const int nextM = pick_next_move(style, intensity, n, heavyBeat);
                begin_move(nextM, actors, n, stFront, scrRight, style, pace, intensity);
                outCut = true;
            }
            if (currentMove_ == MoveStaccatoTriple && !outCut) {
                const int wantStep = std::clamp(int(shotElapsed_ / (shotBudget_ / 3.0)), 0, 2);
                if (wantStep != staccatoStep_) {
                    staccatoStep_ = wantStep;
                    outCut = true;
                    focusSpring_.reset();
                    camSpring_.reset();
                    hasSmoothDist_ = false;
                    // Also re-check occlusion for next actor in 3-actor flash cut!
                    const int sa = staccatoActors_[wantStep] % n;
                    shotAzBiasDeg_ = find_clear_az_bias(actors, n, sa, stFront, scrRight, 0.f, 190.f);
                }
            }
        }

        // Exact frustum distance solver for any subset of actors (full 1..N ensemble OR 2..3 sub-group!)
        auto solve_subset_framing = [&](const int* ids, int cnt, const V3& camAxisFront,
                                        float hfovDeg, float fillMargin, V3& outCenter) -> float {
            const float hTan = std::tan(0.5f * hfovDeg * 0.017453292519943295f);
            const float vTan = hTan / asp;
            V3 cRight = cross(V3{0.f, 0.f, 1.f}, camAxisFront * -1.f);
            cRight.z = 0.f;
            cRight = length(cRight) > 1e-4f ? unit(cRight) : scrRight;

            float minR =  1e9f, maxR = -1e9f;
            float minZ =  1e9f, maxZ = -1e9f;
            float minF =  1e9f, maxF = -1e9f;
            for (int k = 0; k < cnt; ++k) {
                const int idx = std::clamp(ids[k], 0, n - 1);
                const float sh = stableHeight_[idx];
                const V3 centerPt = actors[idx].pelvis * 0.5f + actors[idx].chest * 0.5f;
                const float footEst = (std::min)(floorZ, actors[idx].head.z - sh + 18.f);
                const float headTop = footEst + sh;
                const V3 pts[2]{
                    {centerPt.x, centerPt.y, footEst},
                    {actors[idx].head.x, actors[idx].head.y, headTop}
                };
                for (const auto& p : pts) {
                    const float pr = dot(p, cRight);
                    const float pf = dot(p, camAxisFront);
                    minR = (std::min)(minR, pr); maxR = (std::max)(maxR, pr);
                    minZ = (std::min)(minZ, p.z); maxZ = (std::max)(maxZ, p.z);
                    minF = (std::min)(minF, pf); maxF = (std::max)(maxF, pf);
                }
            }
            const float halfW = (maxR - minR) * 0.5f + 40.f;
            const float halfH = (maxZ - minZ) * 0.5f + 10.f;
            const float halfDepth = (maxF - minF) * 0.5f;
            outCenter = cRight * ((minR + maxR) * 0.5f) + camAxisFront * ((minF + maxF) * 0.5f)
                      + V3{0.f, 0.f, minZ + (maxZ - minZ) * 0.54f};
            const float dH = halfW / (std::max)(0.1f, hTan * fillMargin);
            const float dV = halfH / (std::max)(0.1f, vTan * fillMargin);
            return (std::max)(155.f, (std::max)(dH, dV) + halfDepth * 0.60f);
        };

        const int allIds[6]{0, 1, 2, 3, 4, 5};

        // Solo framing using STABLE actor standing height + continuous smoothstep rule-of-thirds (ZERO jump!)
        auto solve_solo_framing = [&](int idx, int framingType, float hfovDeg, bool allowRuleThirds, V3& outTarget) -> float {
            const auto& a = actors[idx];
            const float h = stableHeight_[idx];
            const float hTan = std::tan(0.5f * hfovDeg * 0.017453292519943295f);
            const float vTan = hTan / asp;
            float distOut = 180.f;
            if (framingType == 3) {
                outTarget = a.chest * 0.16f + a.head * 0.84f;
                distOut = std::clamp((h * 0.19f) / (std::max)(0.1f, vTan), 86.f, 225.f);
            } else if (framingType == 1) {
                outTarget = a.chest * 0.28f + a.head * 0.72f;
                distOut = std::clamp((h * 0.25f) / (std::max)(0.1f, vTan), 96.f, 255.f);
            } else if (framingType == 0) {
                outTarget = a.pelvis * 0.28f + a.chest * 0.36f + a.head * 0.36f;
                distOut = std::clamp((h * 0.38f) / (std::max)(0.1f, vTan), 135.f, 330.f);
            } else {
                outTarget = {a.pelvis.x * 0.55f + a.head.x * 0.45f,
                             a.pelvis.y * 0.55f + a.head.y * 0.45f,
                             floorZ + h * 0.52f};
                distOut = std::clamp((h * 0.60f) / (std::max)(0.1f, vTan), 185.f, 440.f);
            }
            // Continuous smoothstep + 0.50s damped gaze lead (ZERO 0.28f threshold snap!)
            float wantLead = 0.f;
            if (allowRuleThirds && (framingType == 1 || framingType == 3)) {
                const float lookSide = dot(a.liveFront, scrRight);
                const float mag = smoothstep01((std::abs(lookSide) - 0.15f) / 0.60f);
                const float sign = lookSide >= 0.f ? 1.f : -1.f;
                wantLead = sign * mag * distOut * hTan * 0.12f;
            }
            if (dt > 0.0) smoothLeadX_ += (wantLead - smoothLeadX_) * float(1.0 - std::exp(-dt / 0.50));
            else smoothLeadX_ = wantLead;
            outTarget = outTarget + scrRight * smoothLeadX_;
            return distOut;
        };

        // Evaluate current mode / move!
        V3 desiredFocus{};
        float azDeg = 0.f;
        float elevDeg = 3.f;
        float rollDeg = 0.f;
        float baseHfov = 54.f;
        float rawDist = 240.f;
        int focusActor = 0;
        bool isSoloShot = false;
        bool customCamPos = false;
        V3 explicitCamPos{};
        const float dutchScale = stageDutchRoll.load() ? (style == 0 ? 0.90f : (style == 1 ? 0.50f : 0.30f)) : 0.f;

        float railOffset=0;
        if(mmd){
#include "WuWaLiveMmdCamera.inl"
        }else if(planned){
#include "WuWaLiveShotCamera.inl"
        }else if(mode>=4){
            // 4 steady master, 5 cinema dolly, 6 action-aware stage coverage.
            const bool film=mode==5;
            const float hold=film?7.5f:5.f;
            float energy=0;
            for(int i=0;i<n;++i)energy=(std::max)(energy,actorEnergy_[i]);
            if(mode!=4&&!paused&&shotElapsed_>=hold&&
               (forceCut||energy<115.f||(audioBeat&&energy<185.f)||shotElapsed_>hold+3.f)){
                ++filmShot_;shotElapsed_=0;
                filmFrom_=filmTo_;filmNear_=filmNext_;
                const float side=filmShot_%3==1?1.f:filmShot_%3==2?-1.f:0.f;
                filmTo_=side*(n==2?15.f:film?28.f:20.f);
                filmNext_=(n==1||(n>2&&!film))&&filmShot_%2?1.f:0.f;
                if(filmNext_>0){
                    filmActor_=int(std::max_element(actorEnergy_.begin(),actorEnergy_.begin()+n)-actorEnergy_.begin());
                    if(n>2)filmTo_=(filmActor_<(n/2)?-1.f:1.f)*12.f;
                }
            }
            const float travel=(film?1.55f:.9f)+std::abs(filmTo_-filmFrom_)*.028f+std::abs(filmNear_-filmNext_)*.8f;
            const float phase=std::clamp(float(shotElapsed_)/travel,0.f,1.f);
            const float ease=phase*phase*(3-2*phase);
            const float close=std::lerp(filmNear_,filmNext_,ease);
            azDeg=std::lerp(filmFrom_,filmTo_,ease);
            elevDeg=3.f+close*2.f;
            baseHfov=mode==4?50.f:(film?41.f:49.f)-close*6.f;
            const float angle=azDeg*.01745329252f;
            const V3 axis=unit(stFront*std::cos(angle)+scrRight*std::sin(angle));
            rawDist=solve_subset_framing(allIds,n,axis,baseHfov,.84f,desiredFocus);
            if(close>0){
                V3 bust{};
                const int subject=std::clamp(filmActor_,0,n-1);
                const float nearDist=solve_solo_framing(subject,0,baseHfov,false,bust);
                desiredFocus=desiredFocus+(bust-desiredFocus)*close;
                rawDist=std::lerp(rawDist,nearDist,close);
            }
            if(film){
                rawDist*=1.f+.035f*std::cos(float(orbitTime_)*.56f);
                if(filmShot_>0&&opticsDofEnabled.load())stageDefocus.store(.24f*std::sin(phase*3.14159265f));
                stageCutFade.store(paused?0.f:std::clamp(1.f-musicTimeSec/.55f,0.f,1.f));
            }
            isSoloShot=n==1;
        }else if (mode == 2) {
            // Dynamic Smooth Orbit (Steadicam front-hemisphere sweep, ALL 1..N centered, zero jitter)
            const float spd = 0.68f + 0.26f * intensity;
            const float w = float(orbitTime_) * spd;
            azDeg = std::sin(w) * 60.f;
            elevDeg = 5.f + 9.f * std::sin(w * 0.7f);
            rollDeg = std::cos(w) * 4.2f * dutchScale;
            baseHfov = (n >= 4) ? 58.f : 52.f;
            const float azR = azDeg * 0.017453292519943295f;
            const V3 radTmp = unit(stFront * std::cos(azR) + scrRight * std::sin(azR));
            rawDist = solve_subset_framing(allIds, n, radTmp, baseHfov, 0.84f, desiredFocus) * (0.92f + 0.12f * std::cos(w * 1.1f));
            focusActor = 0;
            isSoloShot = (n == 1);
        } else if (mode == 3) {
            // Focus Actor: silky-smooth lock onto chosen actor's real-time body (Half / Close-Up / Full)
            focusActor = std::clamp(stageDirectorFocus.load(), 0, n - 1);
            isSoloShot = true;
            const int ftype = std::clamp(stageFocusFraming.load(), 0, 2);
            const float w = float(orbitTime_ * 0.62);
            azDeg = std::sin(w) * 26.f;
            elevDeg = (ftype == 1) ? 0.f : 3.f;
            rollDeg = std::sin(w * 0.8f) * 2.2f * dutchScale;
            baseHfov = (ftype == 1) ? 36.f : (ftype == 0 ? 45.f : 52.f);
            rawDist = solve_solo_framing(focusActor, ftype, baseHfov, ftype == 1, desiredFocus);
        } else {
            // Mode 1: Smart 19-Move Beat-Synced Director!
            const float uRaw = std::clamp(float(shotElapsed_ / (std::max)(0.35, shotBudget_)), 0.f, 1.f);
            const float uC = ease_out_cubic(uRaw);
            const float uQ = ease_out_quart(uRaw);
            const float uS = ease_in_out_cubic(uRaw);
            const float sgn = moveDirSign_;
            focusActor = currentActor_ % n;

            switch (currentMove_) {
            case MoveCenterCrashIn: {
                azDeg = -7.f * sgn + 14.f * sgn * uC;
                elevDeg = 5.f - 4.f * uC;
                baseHfov = (n >= 4) ? 58.f : 54.f;
                const V3 rad = unit(stFront * std::cos(azDeg * 0.01745329f) + scrRight * std::sin(azDeg * 0.01745329f));
                rawDist = solve_subset_framing(allIds, n, rad, baseHfov, 0.82f, desiredFocus) * (1.20f - 0.30f * uQ);
                isSoloShot = (n == 1);
                break;
            }
            case MoveSubGroupMid: {
                // Intimate 2-actor duet mid-shot OR 2..3 neighboring actors in a 3..6 troupe!
                azDeg = (-22.f + 44.f * uS) * sgn;
                elevDeg = 3.f - 2.f * uS;
                rollDeg = (-3.5f + 7.0f * uS) * sgn * dutchScale;
                baseHfov = (subGroupCount_ == 2) ? 46.f : 50.f;
                const V3 rad = unit(stFront * std::cos(azDeg * 0.01745329f) + scrRight * std::sin(azDeg * 0.01745329f));
                rawDist = solve_subset_framing(subGroupIds_.data(), subGroupCount_, rad, baseHfov, 0.80f, desiredFocus)
                        * (1.06f - 0.14f * uC);
                // Raise focus slightly toward chests/faces so mid-shot shows crisp expressions & duet interaction!
                desiredFocus.z += 12.f;
                focusActor = subGroupIds_[0] % n;
                isSoloShot = false;
                break;
            }
            case MoveBustCrashZoom: {
                azDeg = std::clamp((-26.f + 14.f * uC) * sgn + shotAzBiasDeg_, -68.f, 68.f);
                elevDeg = 2.f - 3.f * uC;
                rollDeg = (-5.5f + 3.5f * uC) * sgn * dutchScale;
                baseHfov = 36.f;
                rawDist = solve_solo_framing(focusActor, 1, baseHfov, true, desiredFocus) * (1.28f - 0.38f * uQ);
                isSoloShot = true;
                break;
            }
            case MoveFaceTelephoto: {
                azDeg = std::clamp((-14.f + 20.f * uS) * sgn + shotAzBiasDeg_, -68.f, 68.f);
                elevDeg = 1.f;
                rollDeg = (-1.8f + 1.8f * uS) * sgn * dutchScale;
                baseHfov = 30.f;
                rawDist = solve_solo_framing(focusActor, 3, baseHfov, true, desiredFocus) * (1.08f - 0.14f * uS);
                isSoloShot = true;
                break;
            }
            case MoveWideHeroLow: {
                azDeg = std::clamp((22.f - 40.f * uC) * sgn + shotAzBiasDeg_, -68.f, 68.f);
                elevDeg = -10.f + 4.f * uC;
                rollDeg = (6.5f - 4.0f * uC) * sgn * dutchScale;
                baseHfov = 76.f;
                rawDist = solve_solo_framing(focusActor, 2, baseHfov, false, desiredFocus) * (1.06f - 0.22f * uQ);
                isSoloShot = true;
                break;
            }
            case MoveTiltUpReveal: {
                const auto& a = actors[focusActor];
                const float h = stableHeight_[focusActor];
                const float uTilt = ease_out_quart(uRaw);
                azDeg = std::clamp((12.f - 16.f * uTilt) * sgn + shotAzBiasDeg_, -68.f, 68.f);
                elevDeg = -3.f + 5.f * uTilt;
                rollDeg = (4.0f * (1.f - uTilt)) * sgn * dutchScale;
                baseHfov = 46.f - 10.f * uTilt;
                const V3 lowPt{a.pelvis.x, a.pelvis.y, floorZ + h * 0.34f};
                const V3 hiPt = a.chest * 0.26f + a.head * 0.74f;
                desiredFocus = lowPt * (1.f - uTilt) + hiPt * uTilt;
                const float vTan = std::tan(0.5f * baseHfov * 0.01745329f) / asp;
                rawDist = std::clamp((h * (0.42f - 0.18f * uTilt)) / (std::max)(0.1f, vTan), 100.f, 300.f);
                isSoloShot = true;
                break;
            }
            case MoveWhipPanCut: {
                const float whipT = std::clamp(float(shotElapsed_ / 0.20), 0.f, 1.f);
                const float whipU = ease_out_quart(whipT);
                azDeg = std::clamp((66.f * (1.f - whipU) - 8.f * uRaw) * sgn + shotAzBiasDeg_, -72.f, 72.f);
                elevDeg = 2.f - 2.f * whipU;
                rollDeg = (9.0f * (1.f - whipU) + 2.5f * uRaw) * sgn * dutchScale;
                baseHfov = 42.f - 4.f * whipU;
                rawDist = solve_solo_framing(focusActor, 1, baseHfov, true, desiredFocus) * (1.14f - 0.18f * whipU);
                isSoloShot = true;
                break;
            }
            case MoveStaccatoTriple: {
                const int st = std::clamp(staccatoStep_, 0, 2);
                focusActor = staccatoActors_[st] % n;
                const float stepU = ease_out_cubic(std::fmod(uRaw * 3.f, 1.f));
                const float stepSign = (st == 1) ? -sgn : sgn;
                if (staccatoMulti_) {
                    baseHfov = 36.f;
                    azDeg = std::clamp((st == 2 ? 0.f : 20.f * stepSign) + 5.f * stepSign * stepU + shotAzBiasDeg_, -68.f, 68.f);
                    elevDeg = (st == 1 ? -3.f : 2.f);
                    rollDeg = (st == 2 ? 0.f : 5.0f * stepSign) * dutchScale;
                    rawDist = solve_solo_framing(focusActor, 1, baseHfov, true, desiredFocus) * (1.12f - 0.18f * stepU);
                } else {
                    const int ftypes[3]{2, 0, 3};
                    const float fovs[3]{56.f, 44.f, 33.f};
                    baseHfov = fovs[st];
                    azDeg = std::clamp((st == 0 ? -16.f : (st == 1 ? 18.f : 0.f)) * sgn + 5.f * stepSign * stepU + shotAzBiasDeg_, -68.f, 68.f);
                    elevDeg = (st == 0 ? 4.f : (st == 1 ? 1.f : -1.f));
                    rollDeg = (st == 0 ? -3.5f : (st == 1 ? 5.0f : 0.f)) * sgn * dutchScale;
                    rawDist = solve_solo_framing(focusActor, ftypes[st], baseHfov, st == 2, desiredFocus) * (1.10f - 0.14f * stepU);
                }
                isSoloShot = true;
                break;
            }
            case MoveOtsDepth: {
                // True Multi-Actor Over-The-Shoulder Depth Framing: FG actor softly frames side edge while BG subject face is 100% clear!
                isSoloShot = true;
                baseHfov = 33.f;
                const int fg = otsFgActor_ % n;
                const auto& bgA = actors[focusActor];
                const auto& fgA = actors[fg];
                desiredFocus = bgA.chest * 0.24f + bgA.head * 0.76f;
                const float baseD = solve_solo_framing(focusActor, 1, baseHfov, false, desiredFocus);
                V3 sep = fgA.chest - bgA.chest; sep.z = 0.f;
                const float sepLen = length(sep);
                if (n >= 2 && sepLen > 35.f && sepLen < 420.f) {
                    const float sideSign = (dot(sep, scrRight) >= 0.f) ? 1.f : -1.f;
                    // Line from bgA past fgA's outer shoulder, clamped to front hemisphere so we always see bgA's face!
                    V3 axis = unit(sep);
                    if (dot(axis, stFront) < 0.35f) axis = unit(stFront * 0.78f + scrRight * (sideSign * 0.62f));
                    const V3 perp = unit(cross(V3{0.f, 0.f, 1.f}, axis));
                    const float outerSign = (dot(perp, scrRight) * sideSign >= 0.f) ? 1.f : -1.f;
                    const float camDist = (std::max)(baseD * 1.12f, sepLen + 78.f);
                    // Exact similar-triangle shoulder clearance: guarantees >=40 cm clearance past fgA's torso center!
                    const float distNow = camDist * (1.05f - 0.10f * uS);
                    const float camLat = std::clamp(40.f * (distNow / (std::max)(35.f, sepLen)), 44.f, 125.f);
                    explicitCamPos = desiredFocus + axis * distNow + perp * (outerSign * camLat);
                    explicitCamPos.z = (std::max)(floorZ + 96.f, bgA.head.z - 5.f);
                    customCamPos = true;
                    rawDist = camDist;
                    rollDeg = -2.2f * sideSign * dutchScale;
                } else {
                    azDeg = std::clamp(22.f * sgn + shotAzBiasDeg_, -68.f, 68.f);
                    rawDist = baseD;
                }
                break;
            }
            case MoveHighOrbit220: {
                azDeg = (-45.f + 210.f * uS) * sgn;
                elevDeg = 8.f + 6.f * std::sin(uS * 3.14159265f);
                rollDeg = 5.0f * std::sin(uS * 3.14159265f) * sgn * dutchScale;
                baseHfov = (n >= 4) ? 60.f : 56.f;
                const V3 rad = unit(stFront * std::cos(azDeg * 0.01745329f) + scrRight * std::sin(azDeg * 0.01745329f));
                rawDist = solve_subset_framing(allIds, n, rad, baseHfov, 0.80f, desiredFocus) * (1.06f - 0.12f * std::sin(uS * 3.14159265f));
                isSoloShot = (n == 1);
                break;
            }
            case MoveHighDiagonalDive: {
                azDeg = (40.f - 24.f * uC) * sgn;
                elevDeg = 23.f - 13.f * uC;
                rollDeg = (-5.5f + 3.5f * uC) * sgn * dutchScale;
                baseHfov = (n >= 4) ? 62.f : 58.f;
                const V3 rad = unit(stFront * std::cos(azDeg * 0.01745329f) + scrRight * std::sin(azDeg * 0.01745329f));
                rawDist = solve_subset_framing(allIds, n, rad, baseHfov, 0.80f, desiredFocus) * (1.14f - 0.22f * uC);
                isSoloShot = (n == 1);
                break;
            }
            case MoveWhipPullReveal: {
                azDeg = (-18.f + 36.f * uC) * sgn;
                elevDeg = -1.f + 8.f * uC;
                rollDeg = (3.5f * (1.f - uC)) * sgn * dutchScale;
                baseHfov = (n >= 4) ? 62.f : 58.f;
                const V3 rad = unit(stFront * std::cos(azDeg * 0.01745329f) + scrRight * std::sin(azDeg * 0.01745329f));
                rawDist = solve_subset_framing(allIds, n, rad, baseHfov, 0.82f, desiredFocus) * (0.76f + 0.42f * uQ);
                isSoloShot = (n == 1);
                break;
            }
            case MoveActorHalfArcL:
            case MoveActorHalfArcR: {
                const float arcDir = (currentMove_ == MoveActorHalfArcL) ? -1.f : 1.f;
                azDeg = std::clamp((40.f - 58.f * uC) * arcDir + shotAzBiasDeg_, -68.f, 68.f);
                elevDeg = 3.f - 3.f * uC;
                rollDeg = (4.5f - 7.5f * uC) * arcDir * dutchScale;
                baseHfov = 44.f;
                rawDist = solve_solo_framing(focusActor, 0, baseHfov, false, desiredFocus) * (1.06f - 0.14f * uC);
                isSoloShot = true;
                break;
            }
            case MoveWideWhipSweep: {
                azDeg = (52.f - 104.f * uS) * sgn;
                elevDeg = 5.f + 3.f * std::cos(uS * 3.14159265f);
                rollDeg = (-6.0f + 12.0f * uS) * sgn * dutchScale;
                baseHfov = (n >= 4) ? 60.f : 56.f;
                const V3 rad = unit(stFront * std::cos(azDeg * 0.01745329f) + scrRight * std::sin(azDeg * 0.01745329f));
                rawDist = solve_subset_framing(allIds, n, rad, baseHfov, 0.82f, desiredFocus) * 0.98f;
                isSoloShot = (n == 1);
                break;
            }
            case MoveLineupGlide: {
                if (n >= 2) {
                    const float prog = (sgn > 0.f) ? uS : (1.f - uS);
                    const float posF = prog * float(n - 1);
                    const int i0 = std::clamp(int(posF), 0, n - 1);
                    const int i1 = std::clamp(i0 + 1, 0, n - 1);
                    const float frac = posF - float(i0);
                    baseHfov = 42.f;
                    V3 t0{}, t1{};
                    const float d0 = solve_solo_framing(order[i0], 0, baseHfov, false, t0);
                    const float d1 = solve_solo_framing(order[i1], 0, baseHfov, false, t1);
                    desiredFocus = t0 * (1.f - frac) + t1 * frac;
                    rawDist = (d0 * (1.f - frac) + d1 * frac) * 0.98f;
                    azDeg = (-10.f + 20.f * uS) * sgn;
                    elevDeg = 2.f;
                    rollDeg = 2.5f * sgn * dutchScale;
                    focusActor = order[frac < 0.5f ? i0 : i1];
                    isSoloShot = true;
                } else {
                    baseHfov = 44.f;
                    azDeg = (-28.f + 56.f * uS) * sgn;
                    rawDist = solve_solo_framing(0, 0, baseHfov, false, desiredFocus);
                    isSoloShot = true;
                }
                break;
            }
            case MoveDollyZoomPunch: {
                azDeg = std::clamp((-8.f + 16.f * uC) * sgn + shotAzBiasDeg_, -68.f, 68.f);
                elevDeg = 1.f;
                rollDeg = (3.0f * (1.f - uC)) * sgn * dutchScale;
                const float fovStart = (sgn > 0.f) ? 34.f : 70.f;
                const float fovEnd   = (sgn > 0.f) ? 70.f : 34.f;
                baseHfov = fovStart + (fovEnd - fovStart) * uQ;
                rawDist = solve_solo_framing(focusActor, 0, baseHfov, false, desiredFocus);
                isSoloShot = true;
                break;
            }
            case MoveSoftGlidingBust: {
                azDeg = std::clamp((-16.f + 24.f * uS) * sgn + shotAzBiasDeg_, -68.f, 68.f);
                elevDeg = 2.f;
                rollDeg = 0.f;
                baseHfov = 38.f;
                rawDist = solve_solo_framing(focusActor, 1, baseHfov, true, desiredFocus) * (1.06f - 0.12f * uS);
                isSoloShot = true;
                break;
            }
            case MoveOverheadSpin:
            default: {
                azDeg = (-30.f + 60.f * uS) * sgn;
                elevDeg = 26.f - 6.f * uS;
                rollDeg = (-4.5f + 9.0f * uS) * sgn * dutchScale;
                baseHfov = (n >= 4) ? 62.f : 58.f;
                const V3 rad = unit(stFront * std::cos(azDeg * 0.01745329f) + scrRight * std::sin(azDeg * 0.01745329f));
                rawDist = solve_subset_framing(allIds, n, rad, baseHfov, 0.80f, desiredFocus) * (1.06f - 0.12f * uS);
                isSoloShot = (n == 1);
                break;
            }
            }
        }

        // Slow-damped distance filter (0.42s, bypassed on DollyZoom/WhipPull/CrashZoom intentional zoom moves?
        // No: DollyZoom needs instant distance-FOV lock so subject size stays constant, while group/solo jitter gets damped!)
        const bool intentionalFastZoom = (mode == 1) && (
            currentMove_ == MoveDollyZoomPunch || currentMove_ == MoveWhipPullReveal ||
            currentMove_ == MoveCenterCrashIn || currentMove_ == MoveBustCrashZoom ||
            currentMove_ == MoveTiltUpReveal);
        if (!hasSmoothDist_ || dt <= 0.0) {
            smoothDist_ = rawDist;
            hasSmoothDist_ = true;
        } else {
            const double tauD = mmd?.065:planned?.13:intentionalFastZoom ? 0.10 : 0.42;
            smoothDist_ += (rawDist - smoothDist_) * float(1.0 - std::exp(-dt / tauD));
        }

        // Critically-damped 2nd-order spring for focus tracking (silky smooth, zero overshoot, kills async 60/120Hz jitter!)
        const float focusOmega = mmd?21.f:isSoloShot ? 11.0f : 8.0f;
        const V3 smoothedFocus = focusSpring_.step(desiredFocus, float(dt), focusOmega);

        // Apply live user Large-Stage framing overrides (zoom / FOV / height / X-Y shift)
        const float zoom = std::clamp(camZoomScale.load(), 0.40f, 3.00f);
        const float fovOff = std::clamp(camFovOffset.load(), -20.f, 45.f);
        const float manualDz = std::clamp(camHeightTrim.load(), -150.f, 200.f);
        const float offX = std::clamp(camOffsetX.load(), -300.f, 300.f);
        const float offY = std::clamp(camOffsetY.load(), -300.f, 300.f);
        const V3 stageShift = scrRight * offX + stFront * offY;

        V3 lookTarget = smoothedFocus + stageShift;
        V3 desiredCamPos{};
        if (customCamPos) {
            const V3 rel = (explicitCamPos - desiredFocus) * zoom;
            desiredCamPos = lookTarget + rel + V3{0.f, 0.f, manualDz};
        } else {
            const float finalDist = std::clamp(smoothDist_ * zoom, 75.f, 1600.f);
            const float azRad = azDeg * 0.017453292519943295f;
            const float elRad = elevDeg * 0.017453292519943295f;
            const V3 horizDir = unit(stFront * std::cos(azRad) + scrRight * std::sin(azRad));
            desiredCamPos = lookTarget + horizDir * (finalDist * std::cos(elRad))
                          + V3{0.f, 0.f, finalDist * std::sin(elRad) + manualDz};
        }

        desiredCamPos=desiredCamPos+scrRight*railOffset;
        const float minSafeZ = floorZ + (manualDz < 0.f||planned ? 22.f : 88.f);
        desiredCamPos.z = (std::max)(minSafeZ, desiredCamPos.z);

        // Gimbal-stabilized camera position spring (fast enough for crisp whip-pans, silky enough to kill all micro-jitter!)
        const float camOmega = mmd?25.f:(mode == 1 && currentMove_ == MoveWhipPanCut) ? 22.0f : 13.5f;
        V3 camPos = camSpring_.step(desiredCamPos, float(dt), camOmega);
        camPos.z = (std::max)(minSafeZ, camPos.z);

        const V3 lookDir = lookTarget - camPos;
        const float horiz = (std::max)(10.f, std::hypot(lookDir.x, lookDir.y));
        const float pitchDeg = std::clamp(std::atan2(lookDir.z, horiz) * 57.2957795f, -34.f, 18.f);
        const float yawDeg = std::atan2(lookDir.y, lookDir.x) * 57.2957795f;
        // Subtle, silky beat breath (max -1.1 deg, ZERO harsh twitching!)
        const float beatBreath = (mode == 1 || mode == 2) ? (-1.1f * beatKick_) : 0.f;
        const float hfov = std::clamp(baseHfov + fovOff + beatBreath, 26.f, 120.f);

        out7[0] = camPos.x;
        out7[1] = camPos.y;
        out7[2] = camPos.z;
        out7[3] = pitchDeg;
        out7[4] = yawDeg;
        out7[5] = std::clamp(rollDeg, -14.f, 14.f);
        out7[6] = hfov;

        // Exact live focus distance to tracked actor's real head for razor-sharp UE4 DOF!
        const V3 focusPt = isSoloShot ? actors[focusActor].head : V3{liveCenter.x, liveCenter.y, (floorZ + topZ) * 0.5f + 22.f};
        outFocusDist = std::clamp(length(focusPt - camPos), 45.f, 1500.f);
        if(mode>=4){
            if(n>1||planned){
                const float target=std::clamp(length(lookTarget-camPos),45.f,1500.f);
                outFocusDist=target;
            }
            if(filmFocus_<=0)filmFocus_=outFocusDist;
            filmFocus_+=float(1-std::exp(-dt/.18))*(outFocusDist-filmFocus_);
            outFocusDist=filmFocus_;
        }
    }
};

} // namespace wuwa_live_dance
