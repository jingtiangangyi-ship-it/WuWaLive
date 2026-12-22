#pragma once
#include "WuWaLiveCatalog.hpp"
#include "WuWaLiveExpressions.hpp"
#include "WuWaLiveSettings.hpp"
#include "WuWaLiveSharedState.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace wuwa_live_appreciation {

inline bool ready(const wuwa_live_settings::Values& v, const wuwa_live_state::RuntimeStatus& st) {
    return v.enabled && (v.appreciation_enabled || v.appreciation_random_face) && st.in_world && st.host_ready &&
           !st.faulted && st.role_id > 0 && !st.skeleton_path.empty();
}

// Consume WuWaLive's manual cinema state.
// Camera shots and character performances are fully decoupled:
// - Camera runs its own adaptive sequence smoothly without interrupting an active animation.
// - Character completes each action (PLAY_MODE_ONCE) naturally, then chains to the next unplayed action
//   drawn from a true shuffle-bag (every unplayed action is preferred before any repeat).
class Director {
    mutable std::mutex mutex_;
    bool was_cinema_active_{false};
    bool poses_enabled_{false};
    bool faces_enabled_{false};
    bool owned_pose_{false};
    bool looping_pose_{false};
    bool empty_pool_{false};
    std::vector<std::string> empty_pool_favorites_;
    bool owned_face_{false};
    bool pose_seen_playing_{false};
    bool waiting_next_pose_{false};
    uint64_t pose_started_ms_{0};
    uint64_t pose_finished_ms_{0};
    uint64_t player_revision_{0};
    int32_t last_role_id_{0};
    std::string last_picked_id_;
    std::vector<std::string> pool_assets_, played_assets_, recent_assets_;
    std::string pending_asset_;
    size_t last_expression_{0};
    std::vector<size_t> played_faces_;
    uint64_t rng_state_{0x9e3779b97f4a7c15ULL};

    static uint64_t splitmix64(uint64_t x) {
        x += 0x9e3779b97f4a7c15ULL;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
        return x ^ (x >> 31);
    }

    void reseed(uint64_t now_ms, int32_t role_id) {
        const auto hi = static_cast<uint64_t>(
            std::chrono::high_resolution_clock::now().time_since_epoch().count());
        rng_state_ = splitmix64(rng_state_ ^ hi ^ (now_ms * 0x9e3779b97f4a7c15ULL) ^
                                (static_cast<uint64_t>(static_cast<uint32_t>(role_id)) << 32));
        if (rng_state_ == 0) rng_state_ = 0x123456789abcdef0ULL;
    }

    uint64_t next_rand() {
        rng_state_ += 0x9e3779b97f4a7c15ULL;
        return splitmix64(rng_state_);
    }

    const wuwa_live_catalog::Entry* pick_shuffle_entry(
        const std::vector<const wuwa_live_catalog::Entry*>& pool) {
        using Entry = wuwa_live_catalog::Entry;
        empty_pool_ = pool.empty();
        if (empty_pool_) {
            pool_assets_.clear();
            played_assets_.clear();
            recent_assets_.clear();
            pending_asset_.clear();
            owned_pose_ = false;
            return nullptr;
        }
        // Skin and protagonist aliases may resolve to the same animation.
        std::vector<std::string> assets;
        assets.reserve(pool.size());
        for (const auto* e : pool) assets.push_back(e->asset_path);
        std::sort(assets.begin(), assets.end());
        assets.erase(std::unique(assets.begin(), assets.end()), assets.end());
        if (assets != pool_assets_) {
            pool_assets_ = std::move(assets);
            played_assets_.clear();
            recent_assets_.clear();
        }
        if (played_assets_.size() == pool_assets_.size()) played_assets_.clear();
        std::vector<const Entry*> available, preferred;
        for (const auto* e : pool) {
            if (std::find(played_assets_.begin(), played_assets_.end(), e->asset_path) != played_assets_.end()) continue;
            available.push_back(e);
            if (std::find(recent_assets_.begin(), recent_assets_.end(), e->asset_path) == recent_assets_.end() &&
                e->id != last_picked_id_) preferred.push_back(e);
        }
        const auto& choices = preferred.empty() ? available : preferred;
        if (choices.empty()) return nullptr;
        return choices[static_cast<size_t>(next_rand() % choices.size())];
    }

    void record_pick(bool started) {
        // A failed load is skipped for this pass only. Only real playback
        // contributes to the exclusion window across passes.
        played_assets_.push_back(pending_asset_);
        if (started) {
            recent_assets_.push_back(pending_asset_);
            if (recent_assets_.size() > pool_assets_.size() / 2) recent_assets_.erase(recent_assets_.begin());
        }
    }

    size_t pick_shuffle_face(int32_t face_capabilities) {
        using namespace wuwa_live_expressions;
        std::vector<size_t> all_faces;
        std::vector<size_t> unplayed;
        for (size_t id = 1; id < presets.size(); ++id) {
            if (!presets[id].friendly || !supported(id, face_capabilities)) continue;
            all_faces.push_back(id);
            if (std::find(played_faces_.begin(), played_faces_.end(), id) == played_faces_.end()) {
                unplayed.push_back(id);
            }
        }
        if (all_faces.empty()) return 0;
        if (unplayed.empty()) {
            played_faces_.clear();
            for (size_t id : all_faces) {
                if (id != last_expression_) unplayed.push_back(id);
            }
            if (unplayed.empty()) unplayed = all_faces;
        }
        const size_t chosen = unplayed[static_cast<size_t>(next_rand() % unplayed.size())];
        played_faces_.push_back(chosen);
        return chosen;
    }

public:
    void reset() {
        std::scoped_lock lock(mutex_);
        was_cinema_active_ = false;
        owned_pose_ = false;
        owned_face_ = false;
        pose_seen_playing_ = false;
        waiting_next_pose_ = false;
        pose_started_ms_ = 0;
        pose_finished_ms_ = 0;
        player_revision_ = 0;
        last_role_id_ = 0;
        last_picked_id_.clear();
        pool_assets_.clear();
        played_assets_.clear();
        recent_assets_.clear();
        last_expression_ = 0;
        played_faces_.clear();
        wuwa_live_state::bus.appreciation_active.store(false, std::memory_order_relaxed);
    }

    // 返回本次 tick 是否发出了新姿势或停止指令（便于单测与诊断）
    int tick(uint64_t now_ms) {
        std::scoped_lock lock(mutex_);
        if (wuwa_live_native_bones::studio.running() ||
            wuwa_live_state::bus.library_owned.load(std::memory_order_acquire)) {
            was_cinema_active_ = owned_pose_ = owned_face_ = false;
            pose_seen_playing_ = waiting_next_pose_ = false;
            wuwa_live_state::bus.appreciation_active.store(false, std::memory_order_relaxed);
            return 0;
        }
        const auto v = wuwa_live_settings::store.get();
        const auto st = wuwa_live_state::bus.read_status();
        const auto cam = wuwa_live_state::bus.read_camera();

        const bool cinema = cam.idle_cinema_active;
        const bool eligible = ready(v, st);

        // 切人或离开世界时重置电影鉴赏归属；同角色新开电影保留已播记录以优先播未演过的动作
        if (!st.in_world || st.player_revision != player_revision_) {
            player_revision_ = st.player_revision;
            was_cinema_active_ = false;
            owned_pose_ = false;
            owned_face_ = false;
            pose_seen_playing_ = false;
            waiting_next_pose_ = false;
            if (!st.in_world || st.role_id != last_role_id_) {
                last_role_id_ = st.role_id;
                last_picked_id_.clear();
                pool_assets_.clear();
                played_assets_.clear();
                recent_assets_.clear();
                last_expression_ = 0;
                played_faces_.clear();
            }
        }

        // 离开电影模式或关闭鉴赏开关 -> 若当前姿势由鉴赏模式发起，平滑停止
        if (!cinema || !eligible) {
            int action = 0;
            if (owned_pose_ || owned_face_) {
                if (owned_pose_) wuwa_live_state::bus.request_appreciation_stop(owned_face_);
                else wuwa_live_state::bus.request_face("M|FADE");
                action = -1;
            }
            was_cinema_active_ = false;
            owned_pose_ = false;
            owned_face_ = false;
            pose_seen_playing_ = false;
            waiting_next_pose_ = false;
            wuwa_live_state::bus.appreciation_active.store(false, std::memory_order_relaxed);
            return action;
        }

        wuwa_live_state::bus.appreciation_active.store(true, std::memory_order_relaxed);
        if (!v.appreciation_enabled && owned_pose_) {
            wuwa_live_state::bus.request_appreciation_stop(false);
            owned_pose_ = false;
            pose_seen_playing_ = false;
            waiting_next_pose_ = false;
        }
        if (!v.appreciation_random_face && owned_face_) {
            wuwa_live_state::bus.request_face("M|FADE");
            owned_face_ = false;
            last_expression_ = 0;
        }

        const bool just_entered = !was_cinema_active_;
        const bool start_poses = v.appreciation_enabled && !poses_enabled_;
        const bool start_faces = v.appreciation_random_face && !faces_enabled_;
        poses_enabled_ = v.appreciation_enabled;
        faces_enabled_ = v.appreciation_random_face;
        was_cinema_active_ = true;

        const bool loop = v.appreciation_cadence == 2;
        if (owned_pose_ && looping_pose_ != loop && (st.playing || st.loading)) {
            wuwa_live_state::bus.request_set_play_mode(loop ? wuwa_live_state::PLAY_MODE_LOOP
                                                           : wuwa_live_state::PLAY_MODE_ONCE, true);
            looping_pose_ = loop;
            waiting_next_pose_ = false;
        }
        bool should_pick = false;
        if (just_entered || start_poses) {
            empty_pool_ = false;
            reseed(now_ms, st.role_id);
            pose_seen_playing_ = false;
            waiting_next_pose_ = false;
            should_pick = true;
        } else if (empty_pool_ && v.appreciation_enabled) {
            should_pick = v.appreciation_all_idles || wuwa_live_settings::store.favorites() != empty_pool_favorites_;
        } else if (v.appreciation_enabled && v.appreciation_cadence < 2 && owned_pose_) {
            // Decoupled from camera shot cuts: let the current performance finish completely!
            if (st.playing && !st.paused) {
                if (!pose_seen_playing_) record_pick(true);
                pose_seen_playing_ = true;
                waiting_next_pose_ = false;
            }
            const bool native_finished = pose_seen_playing_ && !st.playing && !st.loading;
            const bool cross_held_end = pose_seen_playing_ && st.stage == "CROSS_HELD_END" && !st.loading;
            const bool load_failed_idle = !pose_seen_playing_ && !st.playing && !st.loading &&
                                          now_ms >= pose_started_ms_ + 2500;
            if (native_finished || cross_held_end || load_failed_idle) {
                if (!waiting_next_pose_) {
                    waiting_next_pose_ = true;
                    pose_finished_ms_ = now_ms;
                }
                const uint64_t rest_ms = (v.appreciation_cadence == 1) ? 1800 : 300;
                if (now_ms >= pose_finished_ms_ + rest_ms) {
                    if (load_failed_idle) record_pick(false);
                    should_pick = true;
                    waiting_next_pose_ = false;
                    pose_seen_playing_ = false;
                }
            }
        }

        if (!should_pick && !start_faces) return 0;

        const wuwa_live_catalog::Entry* picked = nullptr;
        if (should_pick && v.appreciation_enabled) {
            bool using_default = false;
            const auto& catalog = wuwa_live_catalog::catalog;
            const auto favorites = wuwa_live_settings::store.favorites();
            const auto pool = v.appreciation_all_idles
                ? catalog.natural_idles_for(st.role_id, st.skeleton_path)
                : catalog.resolved_appreciation_pool(favorites,
                    st.role_id, st.role_key, st.body_type, st.skeleton_path, using_default);
            picked = pick_shuffle_entry(pool);
            if (empty_pool_) empty_pool_favorites_ = favorites;
        }

        if (picked) {
            looping_pose_ = loop;
            pending_asset_ = picked->asset_path;
            last_picked_id_ = picked->id;
            owned_pose_ = true;
            pose_seen_playing_ = false;
            waiting_next_pose_ = false;
            pose_started_ms_ = now_ms;
        }

        std::string face_path;
        if (v.appreciation_random_face && st.morph_count > 0) {
            using namespace wuwa_live_expressions;
            const size_t next_face = pick_shuffle_face(st.face_capabilities);
            if (next_face > 0) {
                last_expression_ = next_face;
                face_path = command(last_expression_, v.face_intensity, st.face_capabilities);
                owned_face_ = true;
            }
        } else if (owned_face_) {
            face_path = "M|FADE";
            owned_face_ = false;
            last_expression_ = 0;
        }

        if (!picked) {
            if (!face_path.empty()) {
                wuwa_live_state::bus.request_face(face_path);
                return 1;
            }
            return 0;
        }
        // Continuous mode plays each action once completely (PLAY_MODE_ONCE) so it finishes cleanly
        // before chaining to the next unplayed action; "On entry only" loops the single entry action.
        const int32_t mode = (v.appreciation_cadence < 2)
            ? wuwa_live_state::PLAY_MODE_ONCE
            : wuwa_live_state::PLAY_MODE_LOOP;
        const std::string cmd = wuwa_live_catalog::catalog.library_command(
            *picked, st.role_id, st.skeleton_path, mode);
        if (cmd.empty()) {
            owned_pose_ = false;
            if (!face_path.empty()) {
                wuwa_live_state::bus.request_face(face_path);
                return 1;
            }
            return 0;
        }
        if (wuwa_live_state::bus.request_play(cmd, mode, face_path, true)) return 1;
        owned_pose_ = owned_face_ = false;
        return 0;
    }

    std::string last_picked_id() const {
        std::scoped_lock lock(mutex_);
        return last_picked_id_;
    }
};

inline Director director;

} // namespace wuwa_live_appreciation
