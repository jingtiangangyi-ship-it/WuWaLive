#pragma once
#include <Windows.h>
#include <cstdint>
#include <array>

namespace wuwa_live_f11 {
void prepare();
using Log = void (*)(const char*);
void configure(HMODULE module, const wchar_t* profile_root, Log log);
// Called only by the native extension callback. Never uses ReShade's ImGui.
enum class Touch { no_host, preparing, ready, failed };
using Failure = std::array<char, 320>;
Touch touch(std::uint32_t language, Failure& failure);
bool visible();
void forward_pointer(HWND game,bool right,short wheel,bool middle=false);
bool standalone_sync(HWND game_hwnd, bool open, std::uint32_t language, const char* hotkey_hint);
bool standalone_visible();
bool standalone_consume_close();
bool photo_panel_sync(HWND game_hwnd, bool open, std::uint32_t language);
bool photo_panel_visible();
bool photo_panel_consume_close();
void shutdown();
}
