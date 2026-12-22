#pragma once

#include <Windows.h>
#include <cstdint>
#include <string>

namespace wuwa_live_embedded {

struct Renderer;
enum class Action { none, camera, close, reset, collapse };
enum class DrawMode { standalone, hosted, photo };

// Create during worker prewarm, then hand the context to its single UI thread.
Renderer* create(HMODULE module, const wchar_t* profile_root);
Renderer* create_with_font_directory(HMODULE module, const wchar_t* profile_root, const wchar_t* font_directory);
void destroy(Renderer* renderer);
void close_preview(Renderer* renderer);
bool draw(Renderer* renderer, int width, int height, std::uint32_t language, float pixel_scale=1.f,bool hosted=false);
bool draw_mode(Renderer* renderer, int width, int height, std::uint32_t language, float pixel_scale, DrawMode mode);
void set_hotkey_hint(Renderer* renderer, const char* hint);
int preferred_height(Renderer* renderer);
int preferred_width(Renderer* renderer);
void restore_editor(Renderer* renderer);
const char* font_metrics(Renderer* renderer);
struct FontTextureStats {std::uint64_t bytes;unsigned live,creates,updates,retires;};
FontTextureStats font_texture_stats(Renderer* renderer);
// The last successful draw produced a tightly packed, top-down BGRA image.
const std::uint32_t* pixels(Renderer* renderer);

void mouse_move(Renderer* renderer, float x, float y);
void mouse_button(Renderer* renderer, int button, bool down);
void mouse_wheel(Renderer* renderer, float vertical);
void key(Renderer* renderer, unsigned vk, bool down);
void character(Renderer* renderer, wchar_t code_unit);
void focus(Renderer* renderer, bool focused);
bool wants_text(Renderer* renderer);
bool caret(Renderer* renderer, float& x, float& y);
// Pass nullptr to retrieve the most recent create error on this thread.
const char* last_error(Renderer* renderer);
Action consume_action(Renderer* renderer);

} // namespace wuwa_live_embedded
