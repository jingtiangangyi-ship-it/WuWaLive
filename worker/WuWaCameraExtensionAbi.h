#pragma once
#ifndef WUWA_CAMERA_EXTENSION_ABI_H
#define WUWA_CAMERA_EXTENSION_ABI_H
#include <cstdint>

extern "C" {

inline constexpr uint32_t WUWACAMERA_EXT_ABI_VERSION = 1;

enum WuWaCameraUiColorRole : int32_t {
    WUWACAMERA_UI_COLOR_TITLE = 0,
    WUWACAMERA_UI_COLOR_PRIMARY = 1,
    WUWACAMERA_UI_COLOR_MUTED = 2,
    WUWACAMERA_UI_COLOR_DISABLED = 3,
    WUWACAMERA_UI_COLOR_ACCENT = 4,
    WUWACAMERA_UI_COLOR_OK = 5,
    WUWACAMERA_UI_COLOR_ERR = 6
};

struct WuWaCameraSnapshotV1 {
    uint32_t size;
    uint32_t valid;
    float camera_pos[3];
    float camera_rot[3];
    float fov;
    float character_root[3];
    float character_head[3];
    uint32_t head_valid;
    uint32_t mode;
    uint32_t idle_cinema_active;
    uint32_t language;
    uint32_t settings_open;
    uint64_t tick_ms;
    uint64_t pawn;
    // V1.1 电影模式切镜同步（按 size 向后兼容）
    int32_t idle_cinema_shot_index;
    uint32_t idle_cinema_shot_seq;
    float idle_cinema_cut_fade;
};

struct WuWaCameraUiApiV1 {
    uint32_t size;
    float avail_width;
    uint32_t language;
    uint32_t framed;

    int  (__cdecl* begin_card)(void* ui_ctx, const char* id);
    void (__cdecl* end_card)(void* ui_ctx);
    void (__cdecl* vspace)(void* ui_ctx, float px);
    void (__cdecl* same_line)(void* ui_ctx, float spacing);

    void (__cdecl* text)(void* ui_ctx, const char* utf8, int32_t color_role);
    void (__cdecl* text_wrapped)(void* ui_ctx, const char* utf8, int32_t color_role);
    void (__cdecl* card_header)(void* ui_ctx, const char* title_utf8, const char* badge_utf8, int32_t badge_color_role);
    void (__cdecl* divider)(void* ui_ctx);

    int  (__cdecl* check_box)(void* ui_ctx, const char* id, const char* label_utf8, int32_t* value_inout, int32_t enabled);
    int  (__cdecl* pill_button)(void* ui_ctx, const char* id, const char* label_utf8, float width, float height, int32_t selected, int32_t enabled);

    int  (__cdecl* begin_scroll)(void* ui_ctx, const char* id, float width, float height);
    void (__cdecl* end_scroll)(void* ui_ctx);
    float (__cdecl* get_avail_width)(void* ui_ctx);
};

struct WuWaCameraExtensionTabV1 {
    uint32_t size;
    uint32_t abi_version;
    const char* id;
    void* user_data;

    const char* (__cdecl* get_tab_title)(void* user_data, uint32_t language);
    void (__cdecl* render_tab)(void* user_data, const WuWaCameraUiApiV1* ui_api, void* ui_ctx);
    void (__cdecl* reset_tab)(void* user_data);
};

inline constexpr uint32_t WUWACAMERA_BONE_ABI_VERSION = 1;

enum WuWaCameraBoneHostState : uint32_t {
    WUWACAMERA_BONE_WAITING = 0,
    WUWACAMERA_BONE_READY = 1,
    WUWACAMERA_BONE_LEGACY_LIVE = 2,
    WUWACAMERA_BONE_ENTRY_UNAVAILABLE = 3,
    WUWACAMERA_BONE_CLOSED = 4
};

// The pose arrays contain 48-byte native float transforms. All pointers are
// borrowed for the duration of the callback. Only local_copy is writable.
struct WuWaCameraBoneEvaluationV1 {
    uint32_t size;
    uint32_t bone_count;
    uintptr_t mesh;
    uintptr_t asset;
    const void* stock_local;
    const void* stock_component;
    void* local_copy;
    const void* visual_component;
};

struct WuWaCameraBoneConsumerV1 {
    uint32_t size;
    uint32_t version;
    void* context;
    int (__cdecl* rig_ready)(void* context);
    // Zero relinquishes the pose. A nonzero ticket owns the evaluation even if
    // prepare returns zero to request an unmodified capture or a pass-through.
    uint64_t (__cdecl* select)(void* context, uintptr_t mesh, uintptr_t asset);
    int (__cdecl* prepare)(void* context, uint64_t ticket, const WuWaCameraBoneEvaluationV1* evaluation);
    void (__cdecl* finish)(void* context, uint64_t ticket, const WuWaCameraBoneEvaluationV1* evaluation);
};

struct WuWaCameraBoneHostV1 {
    uint32_t size;
    uint32_t version;
    uint64_t (__cdecl* register_consumer)(const WuWaCameraBoneConsumerV1* consumer);
    // Closes the lease before waiting. Zero means the closed slot is still
    // draining and the consumer must keep its context alive and retry.
    int (__cdecl* unregister_consumer)(uint64_t lease);
    uint32_t (__cdecl* state)();
};

struct WuWaCameraExtensionHostV1 {
    uint32_t size;
    uint32_t abi_version;

    int  (__cdecl* register_tab)(const WuWaCameraExtensionTabV1* tab);
    void (__cdecl* unregister_tab)(const char* id);
    int  (__cdecl* get_camera_snapshot)(WuWaCameraSnapshotV1* out_snapshot);
    // V1.1 鉴赏模式联动：立即请求进入电影模式（可选自动关闭 F11 设置面板）
    int  (__cdecl* request_idle_cinema)(int32_t close_settings_panel);
    const WuWaCameraBoneHostV1* (__cdecl* get_bone_host)();
};

using WuWaCameraGetExtensionHostV1Fn = const WuWaCameraExtensionHostV1* (__cdecl*)();

} // extern "C"

#endif // WUWA_CAMERA_EXTENSION_ABI_H
