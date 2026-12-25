#pragma once
#include "WuWaLiveNativeBones.hpp"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace wuwa_live_state {

enum class CommandKind : int32_t {
    none = 0,
    play = 1,
    stop = 2,
    toggle_pause = 3,
    set_loop = 4,
    face = 5,
    set_rate = 6
};

// 0 = 单次播放, 1 = UE 原生无缝循环 (LoopCount=9999), 2 = 播完定格 (拍照末帧定格)
inline constexpr int32_t PLAY_MODE_ONCE = 0;
inline constexpr int32_t PLAY_MODE_LOOP = 1;
inline constexpr int32_t PLAY_MODE_HOLD_END = 2;

struct CommandSnapshot {
    uint64_t seq{0};
    CommandKind kind{CommandKind::none};
    std::string asset_path;
    int32_t play_mode{PLAY_MODE_LOOP};
    bool loop{true}; // 兼容保留：play_mode == PLAY_MODE_LOOP
};

struct RuntimeStatus {
    bool host_ready{false};
    bool in_world{false};
    bool faulted{false};
    int32_t role_id{0};
    int32_t skin_id{0};
    int32_t model_id{0};
    std::string body_type;
    std::string role_key;
    std::string mesh_path;
    std::string skeleton_path;
    uint64_t player_revision{0};
    bool playing{false};
    bool paused{false};
    bool loading{false};
    bool look_at_active{false};
    bool look_at_yielded{false};
    int32_t face_capabilities{0};
    bool photo_mode_active{false};
    bool photo_ui_hidden{false};
    int32_t morph_count{0};
    int32_t expression_id{0};
    std::string active_asset_path;
    std::string stage;
    std::string last_error;
};

struct CameraFeed {
    bool valid{false};
    bool from_wuwa_camera{false};
    bool settings_open{false};
    bool idle_cinema_active{false};
    bool first_person_active{false};
    int32_t idle_cinema_shot_index{-1};
    uint32_t idle_cinema_shot_seq{0};
    float idle_cinema_cut_fade{0.0f};
    float letterbox{};
    bool hide_hud{};
    float pos[3]{};
    uintptr_t pawn{0};
    uint64_t tick_ms{0};
};

struct FaceSchema {
    int32_t role{}, skin{};
    std::string mesh;
    std::vector<std::string> channels;
    uint64_t revision{};
    bool matches(const RuntimeStatus& status) const {
        return status.in_world && role==status.role_id && skin==status.skin_id && mesh==status.mesh_path;
    }
};

class Bus {
    mutable std::mutex mutex_;
    CommandSnapshot cmd_{};
    CommandSnapshot face_{};
    uint64_t sequence_{0};
    RuntimeStatus status_{};
    CameraFeed camera_{};
    FaceSchema face_schema_{};

    void set_face(const std::string& recipe) {
        face_.seq = ++sequence_;
        face_.kind = CommandKind::face;
        face_.asset_path = recipe;
    }

public:
    void update_face_schema(FaceSchema schema) {
        std::scoped_lock lock(mutex_);
        schema.revision=face_schema_.revision+1;
        face_schema_=std::move(schema);
    }
    FaceSchema read_face_schema() const {
        std::scoped_lock lock(mutex_);
        return face_schema_;
    }
    std::atomic<bool> host_fused{false};
    std::atomic<bool> panel_visible{false};
    std::atomic<bool> live_canvas_visible{false};
    std::atomic<bool> photo_panel_open{false};
    std::atomic<bool> standalone_cursor_wanted{false};
    std::atomic<bool> start_appreciation_requested{false};
    std::atomic<bool> appreciation_active{false};
    std::atomic<bool> cinema_requested{false};
    std::atomic<bool> library_owned{false};
    std::atomic<bool> library_seen_active{false};
    std::atomic<uint32_t> library_idle_reports{0};
    std::atomic<int> library_rate_percent{100};

    bool request_play(const std::string& asset_path, int32_t play_mode, const std::string& face_path = {}, bool director = false) {
        std::scoped_lock lock(mutex_);
        if (director && library_owned.load(std::memory_order_relaxed)) return false;
        cmd_.seq = ++sequence_;
        cmd_.kind = CommandKind::play;
        cmd_.asset_path = asset_path;
        const bool manual_lib = !director && (asset_path.starts_with("N|") || asset_path.starts_with("X|"));
        library_owned.store(manual_lib, std::memory_order_release);
        library_seen_active.store(false, std::memory_order_release);
        library_idle_reports.store(0, std::memory_order_release);
        cmd_.play_mode = (play_mode >= 0 && play_mode <= 2) ? play_mode : PLAY_MODE_LOOP;
        cmd_.loop = (cmd_.play_mode == PLAY_MODE_LOOP);
        if (!face_path.empty()) set_face(face_path);
        return true;
    }

    void request_play(const std::string& asset_path, bool loop) {
        request_play(asset_path, loop ? PLAY_MODE_LOOP : PLAY_MODE_ONCE);
    }

    void request_face(const std::string& asset_path) {
        std::scoped_lock lock(mutex_);
        set_face(asset_path);
    }

    void request_stop() {
        std::scoped_lock lock(mutex_);
        cmd_.seq = ++sequence_;
        cmd_.kind = CommandKind::stop;
        cmd_.asset_path.clear();
        library_owned.store(false, std::memory_order_release);
        library_seen_active.store(false, std::memory_order_release);
        library_idle_reports.store(0, std::memory_order_release);
    }

    void request_appreciation_stop(bool fade_face) {
        std::scoped_lock lock(mutex_);
        if (library_owned.load(std::memory_order_relaxed)) return;
        cmd_.seq = ++sequence_;
        cmd_.kind = CommandKind::stop;
        cmd_.asset_path = "KEEP_MORPH";
        if (fade_face) set_face("M|FADE");
    }

    void request_toggle_pause() {
        std::scoped_lock lock(mutex_);
        cmd_.seq = ++sequence_;
        cmd_.kind = CommandKind::toggle_pause;
    }

    void request_set_play_mode(int32_t play_mode, bool director = false) {
        std::scoped_lock lock(mutex_);
        if (director && library_owned.load(std::memory_order_relaxed)) return;
        cmd_.seq = ++sequence_;
        cmd_.kind = CommandKind::set_loop;
        cmd_.play_mode = (play_mode >= 0 && play_mode <= 2) ? play_mode : PLAY_MODE_LOOP;
        cmd_.loop = (cmd_.play_mode == PLAY_MODE_LOOP);
    }

    void request_set_loop(bool loop) {
        request_set_play_mode(loop ? PLAY_MODE_LOOP : PLAY_MODE_ONCE);
    }

    void request_set_rate(float rate) {
        if (std::isfinite(rate))
            library_rate_percent.store(static_cast<int>(std::lround(std::clamp(rate, 0.25f, 2.f)*100.f)));
    }

    void request_start_appreciation() {
        start_appreciation_requested.store(true, std::memory_order_release);
        cinema_requested.store(true, std::memory_order_release);
    }

    bool consume_start_appreciation() {
        return start_appreciation_requested.exchange(false, std::memory_order_acq_rel);
    }

    CommandSnapshot read_command() const {
        std::scoped_lock lock(mutex_);
        return cmd_;
    }

    std::pair<CommandSnapshot, CommandSnapshot> read_commands() const {
        std::scoped_lock lock(mutex_);
        return {cmd_, face_};
    }

    bool update_status(const RuntimeStatus& s) {
        std::scoped_lock lock(mutex_);
        const bool player_changed = s.in_world != status_.in_world || s.role_id != status_.role_id
            || s.skin_id != status_.skin_id || s.model_id != status_.model_id
            || s.mesh_path != status_.mesh_path || s.skeleton_path != status_.skeleton_path;
        const auto player_revision = status_.player_revision + (player_changed ? 1u : 0u);
        status_ = s;
        status_.player_revision = player_revision;
        return player_changed && s.in_world && s.role_id > 0 && !s.mesh_path.empty() && !s.skeleton_path.empty();
    }

    RuntimeStatus read_status() const {
        std::scoped_lock lock(mutex_);
        return status_;
    }

    void update_camera(const CameraFeed& c) {
        std::scoped_lock lock(mutex_);
        camera_ = c;
    }

    CameraFeed read_camera() const {
        std::scoped_lock lock(mutex_);
        return camera_;
    }
};

inline std::array<Bus, 3> guest_buses;
inline Bus& guest_bus = guest_buses[0];
inline Bus bus;

} // namespace wuwa_live_state
