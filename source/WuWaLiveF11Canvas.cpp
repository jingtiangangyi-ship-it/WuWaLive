#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "WuWaLiveF11Canvas.hpp"
#include "WuWaLiveSettings.hpp"
#include "WuWaLiveEmbeddedRenderer.hpp"
#include "WuWaLiveSharedState.hpp"
#include "WuWaLivePreview.hpp"
#include <CommCtrl.h>
#include <imm.h>
#include <windowsx.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

namespace wuwa_live_f11 {
namespace {
constexpr wchar_t canvas_class[] = L"WuWaLiveF11Canvas";
constexpr wchar_t standalone_class[] = L"WuWaLiveStandaloneWindow";
constexpr UINT detach_message = WM_APP + 0x731;
constexpr UINT standalone_quit_message = WM_APP + 0x732;
constexpr UINT standalone_sync_message = WM_APP + 0x733;
constexpr UINT_PTR subclass_id = 0x574c4631;
struct BlitSurface {
    HDC mem_dc{};
    HBITMAP bmp{};
    HGDIOBJ old_bmp{};
    std::uint32_t* bits{};
    int width{}, height{};
    uint64_t uploaded_gen{};

    void reset() noexcept {
        if (mem_dc) {
            if (old_bmp) SelectObject(mem_dc, old_bmp);
            DeleteDC(mem_dc);
        }
        if (bmp) DeleteObject(bmp);
        mem_dc = nullptr; bmp = nullptr; old_bmp = nullptr; bits = nullptr;
        width = height = 0; uploaded_gen = 0;
    }
    bool ensure(HDC ref_dc, int w, int h) noexcept {
        if (w <= 0 || h <= 0) return false;
        if (mem_dc && bmp && bits && width == w && height == h) return true;
        reset();
        mem_dc = CreateCompatibleDC(ref_dc);
        if (!mem_dc) return false;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* raw{};
        bmp = CreateDIBSection(mem_dc, &info, DIB_RGB_COLORS, &raw, nullptr, 0);
        if (!bmp || !raw) { reset(); return false; }
        old_bmp = SelectObject(mem_dc, bmp);
        bits = static_cast<std::uint32_t*>(raw);
        width = w; height = h; uploaded_gen = 0;
        return true;
    }
    void present(HDC dc, std::mutex& mtx, wuwa_live_embedded::Renderer* renderer,
                 int w, int h, uint64_t gen, const RECT* paint_rc) noexcept {
        if (w <= 0 || h <= 0) return;
        if (ensure(dc, w, h)) {
            bool valid = (uploaded_gen == gen && gen != 0);
            if (!valid) {
                std::scoped_lock rlock(mtx);
                if (const auto* src = wuwa_live_embedded::pixels(renderer)) {
                    std::memcpy(bits, src, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * sizeof(std::uint32_t));
                    uploaded_gen = gen;
                    valid = true;
                }
            }
            if (!valid) return;
            int bx = 0, by = 0, bw = w, bh = h;
            if (paint_rc) {
                bx = std::clamp(static_cast<int>(paint_rc->left), 0, w);
                by = std::clamp(static_cast<int>(paint_rc->top), 0, h);
                const int ex = std::clamp(static_cast<int>(paint_rc->right), bx, w);
                const int ey = std::clamp(static_cast<int>(paint_rc->bottom), by, h);
                bw = ex - bx; bh = ey - by;
            }
            if (bw > 0 && bh > 0) BitBlt(dc, bx, by, bw, bh, mem_dc, bx, by, SRCCOPY);
            return;
        }
        std::scoped_lock rlock(mtx);
        if (const auto* src = wuwa_live_embedded::pixels(renderer)) {
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = w;
            info.bmiHeader.biHeight = -h;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            SetDIBitsToDevice(dc, 0, 0, w, h, 0, 0, 0, h, src, &info, DIB_RGB_COLORS);
        }
    }
};

struct State {
    HMODULE module{}, lifetime{};
    std::wstring profiles;
    Log log{};
    std::atomic<HWND> parent{}, canvas{};
    std::atomic<HWND> owner{};
    HHOOK input_hook{};
    std::mutex admission, input_mutex, renderer_mutex;
    std::deque<MSG> input_queue;
    std::atomic<bool> input_active{false};
    wuwa_live_embedded::Renderer* renderer{};
    std::atomic<bool> stopping{true};
    bool seen{}, shown{}, dirty{}, urgent{}, added_clip{}, sizing{}, host_click{};
    bool primary_sample{}, pointer_captured{}, button_down[3]{}, cursor_inside{}, input_forward_logged{};
    int last_cursor_x{-2147483647}, last_cursor_y{-2147483647};
    int last_raw_screen_x{-2147483647}, last_raw_screen_y{-2147483647};
    std::atomic<bool> left_held{false}, right_held{false}, middle_held{false};
    std::atomic<uint64_t> left_press_seq{0};
    std::atomic<ULONGLONG> last_raw_wheel_ms{0};
    std::atomic<bool> failed{false};
    Failure failure{};
    int width{}, height{}, frame_width{}, frame_height{};
    uint64_t frame_gen{};
    BlitSurface surface{};
    int live_width{},live_height{};
    std::atomic<int> editorSize{};
    RECT native_bounds{};
    float scale=1.f;
    std::uint32_t language{};
    ULONGLONG last_draw{};
    unsigned settling{};
} state;
std::atomic<bool> forwarded_right{false};
std::atomic<bool> forwarded_middle{false};
std::atomic<bool> right_click_logged{false};
bool key_right_sample{false};
bool key_middle_sample{false};

struct StandaloneState {
    HANDLE thread{};
    std::atomic<HWND> window{}, game_hwnd{};
    std::atomic<bool> desired_open{false}, shown{false}, close_requested{false}, failed{false};
    std::atomic<bool> photo_mode{false}, photo_close_requested{false}, wants_text{false};
    std::atomic<bool> input_active{false};
    std::atomic<ULONGLONG> last_raw_wheel_ms{0};
    std::atomic<std::uint32_t> language{0};
    std::mutex config_mutex, input_mutex;
    std::array<char, 32> hotkey_hint{"Esc / F10"};
    std::deque<MSG> input_queue;
    HHOOK input_hook{};
    DWORD hooked_thread{};
    bool dirty{}, urgent{}, moving{}, positioned{}, photo_positioned{}, collapsed{}, styled_photo{};
    POINT move_grab{}, pos{}, photo_pos{}, editorPos{};
    int editorSize{};
    int width{}, height{}, frame_width{}, frame_height{}, rgn_w{}, rgn_h{};
    uint64_t frame_gen{};
    BlitSurface surface{};
    float scale = 4.f / 3.f;
    ULONGLONG last_draw{};
    unsigned settling{};
    int added_cursor_shows{};
} standalone;

void report(const char* text) { if (state.log) state.log(text); }
void fail(const char* code, const char* detail) {
    std::snprintf(state.failure.data(), state.failure.size(), "%s (%s)", code, detail);
    state.failed.store(true, std::memory_order_release);
    report(state.failure.data());
}
void set_button_held(int button, bool down) noexcept {
    state.button_down[button] = down;
    if (button == 0) state.left_held.store(down, std::memory_order_release);
    else if (button == 1) state.right_held.store(down, std::memory_order_release);
    else if (button == 2) state.middle_held.store(down, std::memory_order_release);
}
void release_pointer_buttons() {
    state.pointer_captured = false;
    state.cursor_inside = false;
    state.last_cursor_x = state.last_cursor_y = -2147483647;
    state.last_raw_screen_x = state.last_raw_screen_y = -2147483647;
    std::scoped_lock rlock(state.renderer_mutex);
    for (int button = 0; button < 3; ++button) {
        if (state.button_down[button] && state.renderer)
            wuwa_live_embedded::mouse_button(state.renderer, button, false);
        set_button_held(button, false);
    }
}
void release_focus(bool closing=false) {
    state.input_active = false;
    state.pointer_captured = false;
    state.cursor_inside = false;
    forwarded_right.store(false, std::memory_order_release);
    forwarded_middle.store(false, std::memory_order_release);
    key_right_sample = false;
    key_middle_sample = false;
    state.last_cursor_x = state.last_cursor_y = -2147483647;
    state.last_raw_screen_x = state.last_raw_screen_y = -2147483647;
    { std::scoped_lock lock(state.input_mutex); state.input_queue.clear(); }
    std::scoped_lock rlock(state.renderer_mutex);
    for (int button = 0; button < 3; ++button) {
        if (state.button_down[button] && state.renderer)
            wuwa_live_embedded::mouse_button(state.renderer, button, false);
        set_button_held(button, false);
    }
    if (state.renderer) wuwa_live_embedded::focus(state.renderer, false);
    if(closing)wuwa_live_embedded::close_preview(state.renderer);
}
bool real_cursor_pos(POINT& out) noexcept {
    // WuWaCamera 1.2 hooks GetCursorPos while F11 is open; GetCursorInfo reads the real pointer.
    CURSORINFO info{sizeof(info)};
    if (!GetCursorInfo(&info)) return false;
    out = info.ptScreenPos;
    return true;
}
void apply_mouse_move(int cx, int cy) {
    if (!state.canvas || state.scale <= 0.f) return;
    RECT client{};
    if (GetClientRect(state.canvas, &client))
        state.cursor_inside = PtInRect(&client, POINT{cx, cy}) != FALSE;
    if (cx == state.last_cursor_x && cy == state.last_cursor_y) return;
    state.last_cursor_x = cx;
    state.last_cursor_y = cy;
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if (!state.renderer) return;
        wuwa_live_embedded::mouse_move(state.renderer, cx / state.scale, cy / state.scale);
    }
    state.dirty = true;
}
void apply_button_locked(int button, bool down, int cx, int cy, bool from_parent_forward) {
    if (button < 0 || button > 2 || state.scale <= 0.f) return;
    if (state.canvas) {
        RECT client{};
        if (GetClientRect(state.canvas, &client))
            state.cursor_inside = PtInRect(&client, POINT{cx, cy}) != FALSE;
    }
    state.last_cursor_x = cx;
    state.last_cursor_y = cy;
    if (down == state.button_down[button]) return;
    set_button_held(button, down);
    if (button == 0 && down)
        state.left_press_seq.fetch_add(1, std::memory_order_acq_rel);
    if (button == 1 && down && !right_click_logged.exchange(true, std::memory_order_acq_rel))
        report("WuWaLive: F11_CANVAS_RIGHT_CLICK");
    if (from_parent_forward && !state.input_forward_logged) {
        state.input_forward_logged = true;
        report("WuWaLive: F11_CANVAS_INPUT_FORWARDED");
    }
    if (down) state.input_active = true;
    {
        if (!state.renderer) return;
        if (down) wuwa_live_embedded::focus(state.renderer, true);
        wuwa_live_embedded::mouse_move(state.renderer, cx / state.scale, cy / state.scale);
        wuwa_live_embedded::mouse_button(state.renderer, button, down);
    }
    state.dirty = true;
    state.urgent = true;
}
void apply_mouse_button(int button,bool down,int cx,int cy,bool from_parent_forward) {
    std::scoped_lock lock(state.renderer_mutex);
    apply_button_locked(button,down,cx,cy,from_parent_forward);
}
void poll_hover_cursor() {
    if (!state.shown || state.stopping || GetForegroundWindow() != state.owner) return;
    const HWND canvas = state.canvas.load();
    if (!canvas || !IsWindowVisible(canvas)) return;
    POINT screen{};
    if (!real_cursor_pos(screen)) return;
    // Camera normally forwards the primary button. A resized editor also
    // samples its own client rectangle, including presses without mouse travel.
    const bool primary=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
    const bool changed=primary!=state.primary_sample;
    state.primary_sample=primary;
    if(state.editorSize.load() && changed && primary!=state.left_held.load()){
        POINT pt=screen;
        RECT rect{};
        if(ScreenToClient(canvas,&pt) && GetClientRect(canvas,&rect) && (!primary || PtInRect(&rect,pt))){
            state.pointer_captured=primary;
            apply_mouse_button(0,primary,pt.x,pt.y,false);
        }
    }
    const bool rkey=(GetKeyState(VK_RBUTTON)&0x8000)!=0;
    const bool rchanged=rkey!=key_right_sample;
    key_right_sample=rkey;
    if(rchanged && rkey!=state.right_held.load(std::memory_order_acquire)){
        POINT pt=screen;
        RECT rect{};
        if(ScreenToClient(canvas,&pt) && GetClientRect(canvas,&rect) && (!rkey || PtInRect(&rect,pt))){
            apply_mouse_button(1,rkey,pt.x,pt.y,false);
        }
    }
    const bool mkey=(GetAsyncKeyState(VK_MBUTTON)&0x8000)!=0;
    const bool mchanged=mkey!=key_middle_sample;
    key_middle_sample=mkey;
    if(mchanged && mkey!=state.middle_held.load(std::memory_order_acquire)){
        POINT pt=screen;
        RECT rect{};
        if(ScreenToClient(canvas,&pt) && GetClientRect(canvas,&rect) && (!mkey || PtInRect(&rect,pt))){
            apply_mouse_button(2,mkey,pt.x,pt.y,false);
        }
    }
    if (screen.x == state.last_raw_screen_x && screen.y == state.last_raw_screen_y) return;
    const bool had_sample = state.last_raw_screen_x != -2147483647;
    state.last_raw_screen_x = screen.x;
    state.last_raw_screen_y = screen.y;
    if (!had_sample) return;
    POINT client_pt = screen;
    RECT client{};
    if (!ScreenToClient(canvas, &client_pt) || !GetClientRect(canvas, &client)) return;
    if (PtInRect(&client, client_pt) || state.pointer_captured || state.right_held || state.middle_held) {
        apply_mouse_move(client_pt.x, client_pt.y);
    } else if (state.cursor_inside) {
        state.cursor_inside = false;
        state.last_cursor_x = state.last_cursor_y = -2147483647;
        {
            std::scoped_lock rlock(state.renderer_mutex);
            if (state.renderer) wuwa_live_embedded::mouse_move(state.renderer, -FLT_MAX, -FLT_MAX);
        }
        state.dirty = true;
    }
}
void sync_ime() {
    if (!state.input_active || GetForegroundWindow() != state.owner) return;
    float x{}, y{};
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if (!state.renderer || !wuwa_live_embedded::caret(state.renderer, x, y)) return;
    }
    POINT p{static_cast<LONG>(x*state.scale), static_cast<LONG>(y*state.scale)};
    MapWindowPoints(state.canvas, state.owner, &p, 1);
    if (const auto context = ImmGetContext(state.owner)) {
        COMPOSITIONFORM composition{};
        composition.dwStyle = CFS_POINT;
        composition.ptCurrentPos = p;
        ImmSetCompositionWindow(context, &composition);
        CANDIDATEFORM candidate{};
        candidate.dwStyle = CFS_CANDIDATEPOS;
        candidate.ptCurrentPos = {p.x, p.y + 22};
        ImmSetCandidateWindow(context, &candidate);
        ImmReleaseContext(state.owner, context);
    }
}
void drain_input_locked() {
    std::deque<MSG> events;
    { std::scoped_lock lock(state.input_mutex); events.swap(state.input_queue); }
    for (const auto& event : events) {
        using namespace wuwa_live_embedded;
        if (event.message == WM_CHAR) character(state.renderer, static_cast<wchar_t>(event.wParam));
        else if (event.message==WM_MOUSEWHEEL)
            mouse_wheel(state.renderer,static_cast<float>(GET_WHEEL_DELTA_WPARAM(event.wParam))/WHEEL_DELTA);
        else if (event.message == WM_LBUTTONUP) {
            if (static_cast<uint64_t>(event.wParam) == state.left_press_seq.load(std::memory_order_acquire)) {
                state.pointer_captured = false;
                apply_button_locked(0, false, GET_X_LPARAM(event.lParam), GET_Y_LPARAM(event.lParam), false);
            }
        }
        else if (event.message == WM_RBUTTONDOWN || event.message == WM_RBUTTONUP)
            apply_button_locked(1, event.message == WM_RBUTTONDOWN, GET_X_LPARAM(event.lParam), GET_Y_LPARAM(event.lParam), false);
        else if (event.message == WM_MBUTTONDOWN || event.message == WM_MBUTTONUP)
            apply_button_locked(2, event.message == WM_MBUTTONDOWN, GET_X_LPARAM(event.lParam), GET_Y_LPARAM(event.lParam), false);
        else if (event.message == WM_KEYDOWN || event.message == WM_KEYUP ||
                 event.message == WM_SYSKEYDOWN || event.message == WM_SYSKEYUP)
            key(state.renderer, static_cast<unsigned>(event.wParam), event.message == WM_KEYDOWN || event.message == WM_SYSKEYDOWN);
    }
    if (!events.empty()) { state.dirty = true; state.urgent = true; }
}
bool peek_raw_mouse_buttons(LPARAM raw_handle) noexcept {
    const HWND canvas = state.canvas.load();
    if (!canvas || !raw_handle) return false;
    RAWINPUT raw{};
    UINT size = sizeof(raw);
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(raw_handle), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == UINT(-1) ||
        size < sizeof(RAWINPUTHEADER) || raw.header.dwType != RIM_TYPEMOUSE) return false;
    const USHORT flags = raw.data.mouse.usButtonFlags;
    const bool has_wheel = (flags & RI_MOUSE_WHEEL) != 0;
    if (!has_wheel && !(flags & (RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_UP |
                                 RI_MOUSE_MIDDLE_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_UP))) return false;
    POINT screen{};
    if (!real_cursor_pos(screen)) return false;
    POINT client_pt = screen;
    if (!ScreenToClient(canvas, &client_pt)) return false;
    const LPARAM packed = MAKELPARAM(client_pt.x, client_pt.y);
    RECT bounds{};
    const bool over_canvas = GetClientRect(canvas,&bounds) && PtInRect(&bounds,client_pt);
    bool swallow = false;
    std::deque<MSG> queued;
    if (has_wheel && over_canvas) {
        const SHORT delta = static_cast<SHORT>(raw.data.mouse.usButtonData);
        if (delta != 0) {
            state.last_raw_wheel_ms.store(GetTickCount64(), std::memory_order_release);
            queued.push_back(MSG{canvas, WM_MOUSEWHEEL, MAKEWPARAM(0, delta), packed});
        }
        swallow = true;
    }
    if ((flags & RI_MOUSE_LEFT_BUTTON_UP) && state.left_held.load(std::memory_order_acquire))
        queued.push_back(MSG{canvas, WM_LBUTTONUP, static_cast<WPARAM>(state.left_press_seq.load(std::memory_order_acquire)), packed});
    if ((flags & RI_MOUSE_RIGHT_BUTTON_DOWN) && over_canvas) {
        queued.push_back(MSG{canvas, WM_RBUTTONDOWN, 0, packed});
        swallow = true;
    }
    if ((flags & RI_MOUSE_RIGHT_BUTTON_UP) && (over_canvas || state.right_held.load(std::memory_order_acquire))) {
        queued.push_back(MSG{canvas, WM_RBUTTONUP, 0, packed});
        swallow = true;
    }
    if ((flags & RI_MOUSE_MIDDLE_BUTTON_DOWN) && over_canvas) {
        queued.push_back(MSG{canvas, WM_MBUTTONDOWN, 0, packed});
        swallow = true;
    }
    if ((flags & RI_MOUSE_MIDDLE_BUTTON_UP) && (over_canvas || state.middle_held.load(std::memory_order_acquire))) {
        queued.push_back(MSG{canvas, WM_MBUTTONUP, 0, packed});
        swallow = true;
    }
    if (!queued.empty()) {
        std::scoped_lock lock(state.input_mutex);
        for (const auto& m : queued) state.input_queue.push_back(m);
    }
    return swallow;
}
LRESULT CALLBACK input_hook(int code, WPARAM removed, LPARAM data) {
    if (code >= 0 && removed == PM_REMOVE && !state.stopping && visible()) {
        auto& message = *reinterpret_cast<MSG*>(data);
        if (message.hwnd == state.owner && GetForegroundWindow() == state.owner) {
            if (message.message == WM_INPUT) {
                if (peek_raw_mouse_buttons(message.lParam))
                    message.message = WM_NULL;
            }
            if (message.message == WM_RBUTTONDOWN || message.message == WM_RBUTTONUP ||
                message.message == WM_MBUTTONDOWN || message.message == WM_MBUTTONUP) {
                const HWND canvas=state.canvas.load();
                POINT pt{GET_X_LPARAM(message.lParam),GET_Y_LPARAM(message.lParam)};
                RECT bounds{};
                const bool release=(message.message==WM_RBUTTONUP && state.right_held.load()) ||
                                   (message.message==WM_MBUTTONUP && state.middle_held.load());
                if(canvas && ClientToScreen(message.hwnd,&pt) && ScreenToClient(canvas,&pt) &&
                   GetClientRect(canvas,&bounds) && (release || PtInRect(&bounds,pt))){
                    std::scoped_lock lock(state.input_mutex);
                    state.input_queue.push_back(MSG{canvas,message.message,0,MAKELPARAM(pt.x,pt.y)});
                    message.message=WM_NULL;
                }
            }
            if (message.message == WM_MOUSEWHEEL) {
                const POINT point{GET_X_LPARAM(message.lParam), GET_Y_LPARAM(message.lParam)};
                RECT bounds{};
                if (GetWindowRect(state.canvas.load(),&bounds) && PtInRect(&bounds,point)) {
                    if (GetTickCount64() - state.last_raw_wheel_ms.load(std::memory_order_acquire) >= 35) {
                        std::scoped_lock lock(state.input_mutex);
                        state.input_queue.push_back(message);
                    }
                    message.message = WM_NULL;
                }
            }
            const bool keyboard = message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST;
            if (keyboard) {
                if ((message.wParam == VK_F11 || message.wParam == VK_ESCAPE) && (message.message == WM_KEYDOWN || message.message == WM_KEYUP)) {
                    if (message.message == WM_KEYDOWN && !(message.lParam & (1LL << 30)))
                        PostMessageW(state.parent, WM_CLOSE, 0, 0);
                } else if (state.input_active) {
                    // Generate ordinary/dead-key characters before consuming the key.
                    // IME continues to use the game's existing focused window/context.
                    if (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) TranslateMessage(&message);
                    std::scoped_lock lock(state.input_mutex);
                    state.input_queue.push_back(message);
                } else return CallNextHookEx(nullptr, code, removed, data);
                message.message = WM_NULL;
            } else if (state.input_active && message.message == WM_IME_COMPOSITION && (message.lParam & GCS_RESULTSTR)) {
                if (const auto context = ImmGetContext(message.hwnd)) {
                    const auto bytes = ImmGetCompositionStringW(context, GCS_RESULTSTR, nullptr, 0);
                    if (bytes > 0) {
                        std::wstring text(static_cast<std::size_t>(bytes) / sizeof(wchar_t), L'\0');
                        ImmGetCompositionStringW(context, GCS_RESULTSTR, text.data(), static_cast<DWORD>(bytes));
                        std::scoped_lock lock(state.input_mutex);
                        for (const auto character : text) {
                            MSG typed{}; typed.hwnd = message.hwnd; typed.message = WM_CHAR;
                            typed.wParam = static_cast<WPARAM>(character); state.input_queue.push_back(typed);
                        }
                        message.message = WM_NULL;
                    }
                    ImmReleaseContext(state.owner, context);
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, removed, data);
}
void layout();
// The three editor widths are logical layouts. Size the physical window to
// the work area instead of scaling the original fixed-size F11 panel.
int editor_width(int layout,int available){
    if(layout==940)return std::min(available,std::clamp(available*2/5,640,1024));
    if(layout==960)return available/2;
    if(layout==1180)return std::min(available,std::max(940,available*2/3));
    return available;
}
void fit_content() {
    MONITORINFO monitor{sizeof(monitor)};
    if(!GetMonitorInfoW(MonitorFromWindow(state.parent,MONITOR_DEFAULTTONEAREST),&monitor))return;
    const auto& work=monitor.rcWork;
    int custom_w = 0, pref_h = 0;
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if(!state.renderer)return;
        custom_w = wuwa_live_embedded::preferred_width(state.renderer);
        pref_h = wuwa_live_embedded::preferred_height(state.renderer);
    }
    const float base_w = custom_w > 0 ? static_cast<float>(custom_w) : 480.f;
    if(custom_w>=940){
        const int width=editor_width(custom_w,work.right-work.left);
        const int height=(work.bottom-work.top)*(custom_w==940?70:custom_w==1440?100:90)/100;
        RECT cur{};GetWindowRect(state.parent,&cur);
        const int x=work.right-width;
        if(state.editorSize!=custom_w||cur.right-cur.left!=width||cur.bottom-cur.top!=height){
            state.sizing=true;state.editorSize=custom_w;
            state.live_width=width;state.live_height=height;
            SetWindowPos(state.parent,nullptr,x,work.top,width,height,SWP_NOACTIVATE|SWP_NOZORDER);
            state.sizing=false;
        }
        return;
    }
    if(state.editorSize.load())release_focus();
    state.editorSize=0;
    const float logical_w = base_w + 40.f;
    const float scale = (std::min)(4.f/3.f, (work.right - work.left - 32) / logical_w);
    const int width = static_cast<int>(std::lround(logical_w * scale));
    const float cur_scale = state.scale > 0.1f ? state.scale : scale;
    const float content = pref_h / cur_scale;
    const int height = (std::min)(static_cast<int>(work.bottom - work.top) - 32,
        static_cast<int>(std::ceil(((std::max)(420.f, content) * scale + 2) / (1.f - 58.f / 744.f))));
    const int x = std::clamp(static_cast<int>(state.native_bounds.left), static_cast<int>(work.left),
        (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - width));
    const int y = std::clamp(static_cast<int>(state.native_bounds.top), static_cast<int>(work.top),
        (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - height));
    RECT current{};GetWindowRect(state.parent,&current);
    state.live_width=width;state.live_height=height;
    if(current.left==x&&current.top==y&&current.right-current.left==width&&current.bottom-current.top==height)return;
    state.sizing=true;
    SetWindowPos(state.parent,nullptr,x,y,width,height,SWP_NOACTIVATE|SWP_NOZORDER);
    state.sizing=false;
}
void restore_host_size() {
    RECT current{};
    if(!state.live_width||!GetWindowRect(state.parent,&current)||current.right-current.left!=state.live_width||current.bottom-current.top!=state.live_height)return;
    state.sizing=true;
    SetWindowPos(state.parent,nullptr,0,0,state.native_bounds.right-state.native_bounds.left,state.native_bounds.bottom-state.native_bounds.top,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOMOVE);
    state.sizing=false;
}
void frame() {
    if (state.stopping || !state.shown || state.width <= 0 || state.height <= 0) return;
    bool drawn = false;
    wuwa_live_embedded::Action action = wuwa_live_embedded::Action::none;
    std::string err;
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if (!state.renderer) return;
        drain_input_locked();
        if (state.urgent) state.settling = 2;
        state.urgent = false;
        const int logical_width=state.width;
        const int logical_height=state.height;
        drawn = wuwa_live_embedded::draw(state.renderer, logical_width, logical_height, state.language,state.scale,true);
        if (drawn) {
            state.frame_width = logical_width;
            state.frame_height = logical_height;
            ++state.frame_gen;
            state.last_draw = GetTickCount64();
            state.dirty = false;
            if(state.settling)--state.settling;
            action = wuwa_live_embedded::consume_action(state.renderer);
        } else if (!state.failed) {
            err = wuwa_live_embedded::last_error(state.renderer);
        }
    }
    if (drawn) {
        sync_ime();
        InvalidateRect(state.canvas, nullptr, FALSE);
        fit_content();
        if(wuwa_live_state::bus.consume_start_appreciation() || action==wuwa_live_embedded::Action::close)
            PostMessageW(state.parent, WM_CLOSE, 0, 0);
    } else if (!err.empty() && !state.failed) {
        fail("F11_CANVAS_DRAW_FAILED", err.c_str());
        restore_host_size();
        release_focus();
        state.shown = false;
        ShowWindow(state.canvas, SW_HIDE);
        InvalidateRect(state.parent, nullptr, FALSE);
    }
}
void show(bool value) {
    if (value && state.failed) value = false;
    if (!state.canvas || state.shown == value) return;
    if (value && standalone.shown.load(std::memory_order_acquire)) {
        standalone.desired_open.store(false, std::memory_order_release);
        if (const HWND win = standalone.window.load(std::memory_order_acquire))
            PostMessageW(win, standalone_sync_message, 0, 0);
    }
    state.shown = value;
    if (!value) { release_focus(true);restore_host_size();state.surface.reset(); }
    if(value){GetWindowRect(state.parent,&state.native_bounds);layout();}
    ShowWindow(state.canvas, value ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (value) { state.dirty = true; state.urgent = true; frame(); }
}
void layout() {
    RECT r{};
    if (!GetClientRect(state.parent, &r) || !state.canvas) return;
    int custom_w = 0;
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if (state.renderer) custom_w = wuwa_live_embedded::preferred_width(state.renderer);
    }
    const float base_w = custom_w > 0 ? static_cast<float>(custom_w) : 480.f;
    const float host_w = base_w + 38.f;
    // The native toolbar remains visible and uses the host's actual transform.
    const float host_y=r.bottom/744.f;
    state.width=(std::max)(1,static_cast<int>(std::lround(r.right*base_w/host_w)));
    const int left=(r.right-state.width)/2,top=static_cast<int>(58*host_y);
    state.height=(std::max)(1,static_cast<int>(r.bottom)-top);
    state.scale=state.width/base_w;
    SetWindowPos(state.canvas,HWND_TOP,left,top,state.width,state.height,SWP_NOACTIVATE);
    state.dirty = true;
    state.urgent = true;
}
void detach(HWND parent) {
    show(false);
    state.surface.reset();
    if (state.canvas) DestroyWindow(state.canvas);
    state.canvas = nullptr;
    if (state.input_hook) UnhookWindowsHookEx(state.input_hook);
    state.input_hook = nullptr;
    if (state.added_clip && IsWindow(parent))
        SetWindowLongPtrW(parent, GWL_STYLE, GetWindowLongPtrW(parent, GWL_STYLE) & ~WS_CLIPCHILDREN);
    state.parent = nullptr;
    state.owner = nullptr;
    state.added_clip = false;
    state.shown = false;
    state.live_width=state.live_height=0;
}
LRESULT CALLBACK canvas_proc(HWND window, UINT message, WPARAM key, LPARAM data) {
    using namespace wuwa_live_embedded;
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT p{}; const auto dc = message == WM_PAINT ? BeginPaint(window, &p) : reinterpret_cast<HDC>(key);
        state.surface.present(dc, state.renderer_mutex, state.renderer,
            state.frame_width, state.frame_height, state.frame_gen,
            message == WM_PAINT ? &p.rcPaint : nullptr);
        if (message == WM_PAINT) EndPaint(window, &p);
        return 0;
    }
    case WM_TIMER:
        if (state.shown) {
            if (state.input_active && GetForegroundWindow() != state.owner) release_focus();
            { std::scoped_lock lock(state.renderer_mutex); drain_input_locked(); }
            poll_hover_cursor();
            const auto now = GetTickCount64();
            const auto elapsed = now >= state.last_draw ? (now - state.last_draw) : 250ULL;
            const auto stageMs = wuwa_live_preview::stage_refresh_ms.load(std::memory_order_relaxed);
            const bool readyFrame = wuwa_live_preview::first_frame.load(std::memory_order_acquire);
            const ULONGLONG minPace = state.editorSize.load(std::memory_order_relaxed) >= 1440 ? 25ULL : 0ULL;
            const bool pacedReady = elapsed >= minPace && (readyFrame || state.dirty || state.settling);
            const bool periodic = elapsed >= (stageMs ? static_cast<ULONGLONG>(stageMs) : 250ULL);
            if (state.urgent || pacedReady || periodic) {
                if (readyFrame) wuwa_live_preview::first_frame.exchange(false, std::memory_order_acq_rel);
                frame();
            }
        }
        return 0;
    case WM_MOUSEMOVE: {
        apply_mouse_move(GET_X_LPARAM(data), GET_Y_LPARAM(data));
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0}; TrackMouseEvent(&track);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!state.pointer_captured) {
            state.cursor_inside = false;
            state.last_cursor_x = state.last_cursor_y = -2147483647;
            {
                std::scoped_lock rlock(state.renderer_mutex);
                mouse_move(state.renderer, -FLT_MAX, -FLT_MAX);
            }
            state.dirty = true;
        }
        return 0;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_MBUTTONDOWN:
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: {
        const bool down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK || message == WM_MBUTTONDOWN;
        const int button = message == WM_LBUTTONDOWN || message == WM_LBUTTONUP ? 0 :
                           (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK || message == WM_RBUTTONUP) ? 1 : 2;
        if (button == 0 && !down) state.pointer_captured = false;
        apply_mouse_button(button, down, GET_X_LPARAM(data), GET_Y_LPARAM(data), false);
        return 0;
    }
    case WM_CONTEXTMENU:
        return 0;
    case WM_CAPTURECHANGED:
        if (!state.pointer_captured) release_pointer_buttons();
        return 0;
    case WM_MOUSEWHEEL:
        {
            std::scoped_lock rlock(state.renderer_mutex);
            mouse_wheel(state.renderer, static_cast<float>(GET_WHEEL_DELTA_WPARAM(key)) / WHEEL_DELTA);
        }
        state.dirty = true; state.urgent = true; return 0;
    case WM_NCDESTROY: KillTimer(window, 1); state.surface.reset(); break;
    }
    return DefWindowProcW(window, message, key, data);
}
LRESULT CALLBACK parent_proc(HWND window, UINT message, WPARAM key, LPARAM data, UINT_PTR, DWORD_PTR) {
    if (message == detach_message || message == WM_NCDESTROY) {
        detach(window);
        RemoveWindowSubclass(window, parent_proc, subclass_id);
        if (message == detach_message) { InvalidateRect(window, nullptr, FALSE); return 1; }
    }
    if (message == WM_PAINT && !state.stopping) {
        state.seen = false;
        const auto result = DefSubclassProc(window, message, key, data);
        const bool was_shown = state.shown;
        show(state.seen && IsWindowVisible(window));
        if (was_shown && !state.shown) InvalidateRect(window, nullptr, FALSE);
        return result;
    }
    if (message == WM_SHOWWINDOW && !key) show(false);
    if(message==WM_WINDOWPOSCHANGING&&state.shown&&state.live_width&&!state.sizing&&!state.host_click){
        // Camera periodically reapplies its default page size. Keep Live's
        // measured size only while Live owns the content, never during a tab click.
        auto& position=*reinterpret_cast<WINDOWPOS*>(data);
        if(!(position.flags&SWP_NOMOVE)){
            const int native_width=state.native_bounds.right-state.native_bounds.left,native_height=state.native_bounds.bottom-state.native_bounds.top;
            state.native_bounds={position.x,position.y,position.x+native_width,position.y+native_height};
            MONITORINFO monitor{sizeof(monitor)};
            if(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor)){
                position.x=std::clamp(position.x,static_cast<int>(monitor.rcWork.left),static_cast<int>(monitor.rcWork.right)-state.live_width);
                position.y=std::clamp(position.y,static_cast<int>(monitor.rcWork.top),static_cast<int>(monitor.rcWork.bottom)-state.live_height);
            }
        }
        if(!(position.flags&SWP_NOSIZE)){position.cx=state.live_width;position.cy=state.live_height;}
        RECT current{};GetWindowRect(window,&current);
        if(current.left==position.x&&current.top==position.y)position.flags|=SWP_NOMOVE;
        if(current.right-current.left==position.cx&&current.bottom-current.top==position.cy)position.flags|=SWP_NOSIZE;
    }
    if (state.shown && !state.stopping &&
        (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP ||
         message == WM_RBUTTONDOWN || message == WM_RBUTTONUP ||
         message == WM_MBUTTONDOWN || message == WM_MBUTTONUP ||
         message == WM_MOUSEMOVE || message == WM_MOUSEWHEEL)) {
        // WuWaCamera 1.2's poll_pointer() dispatches pointer messages to the host HWND instead of child canvases.
        if (const HWND canvas = state.canvas.load(); canvas && IsWindowVisible(canvas)) {
            RECT canvas_rect{};
            if (message == WM_MOUSEWHEEL) {
                POINT screen{GET_X_LPARAM(data), GET_Y_LPARAM(data)};
                if (GetWindowRect(canvas, &canvas_rect) && PtInRect(&canvas_rect, screen)) {
                    if (GetTickCount64() - state.last_raw_wheel_ms.load(std::memory_order_acquire) >= 35) {
                        std::scoped_lock rlock(state.renderer_mutex);
                        if (state.renderer)
                            wuwa_live_embedded::mouse_wheel(state.renderer, static_cast<float>(GET_WHEEL_DELTA_WPARAM(key)) / WHEEL_DELTA);
                        state.dirty = true;
                        state.urgent = true;
                    }
                    return 0;
                }
            } else {
                POINT screen{GET_X_LPARAM(data), GET_Y_LPARAM(data)};
                if (GetWindowRect(canvas, &canvas_rect) && ClientToScreen(window, &screen)) {
                    const bool in_canvas = PtInRect(&canvas_rect, screen) != FALSE;
                    const bool host_captured = GetCapture() == window;
                    const bool is_left_down = message == WM_LBUTTONDOWN;
                    const bool is_left_up = message == WM_LBUTTONUP;
                    const bool is_right_down = message == WM_RBUTTONDOWN;
                    const bool is_right_up = message == WM_RBUTTONUP;
                    const bool is_mid_down = message == WM_MBUTTONDOWN;
                    const bool is_mid_up = message == WM_MBUTTONUP;
                    const bool any_held = state.pointer_captured || state.right_held.load(std::memory_order_acquire) || state.middle_held.load(std::memory_order_acquire);
                    const bool take = ((is_left_down || is_right_down || is_mid_down) && in_canvas && !host_captured) ||
                        ((is_left_up || is_right_up || is_mid_up || message == WM_MOUSEMOVE) &&
                         (any_held || (in_canvas && !host_captured)));
                    if (take) {
                        POINT client_pt = screen;
                        ScreenToClient(canvas, &client_pt);
                        if (is_left_down) {
                            state.pointer_captured = true;
                            apply_mouse_button(0, true, client_pt.x, client_pt.y, true);
                        } else if (is_left_up) {
                            state.pointer_captured = false;
                            apply_mouse_button(0, false, client_pt.x, client_pt.y, true);
                        } else if (is_right_down || is_right_up) {
                            apply_mouse_button(1, is_right_down, client_pt.x, client_pt.y, true);
                        } else if (is_mid_down || is_mid_up) {
                            apply_mouse_button(2, is_mid_down, client_pt.x, client_pt.y, true);
                        } else {
                            apply_mouse_move(client_pt.x, client_pt.y);
                        }
                        return 0;
                    }
                }
            }
        }
    }
    if(message==WM_LBUTTONDOWN)state.host_click=true;
    const auto result = DefSubclassProc(window, message, key, data);
    if(message==WM_LBUTTONDOWN)state.host_click=false;
    if (message == WM_SIZE) layout();
    return result;
}
BOOL CALLBACK find_parent(HWND window, LPARAM parameter) {
    wchar_t name[80]{}; GetClassNameW(window, name, 80);
    if (wcscmp(name, L"WuWaFirstPersonSettingsV2") != 0 || !IsWindowVisible(window)) return TRUE;
    *reinterpret_cast<HWND*>(parameter) = window;
    return FALSE;
}
bool attach(HWND parent) {
    state.parent = parent;
    state.owner = GetWindow(parent, GW_OWNER);
    if (!state.owner || GetWindowThreadProcessId(parent, nullptr) != GetCurrentThreadId()) return false;
    if (!state.lifetime && !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&canvas_proc), &state.lifetime)) return false;
    WNDCLASSW wc{}; wc.hInstance = state.module; wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpfnWndProc = canvas_proc; wc.lpszClassName = canvas_class;
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    if (!state.renderer) return false;
    state.canvas = CreateWindowExW(WS_EX_NOPARENTNOTIFY, canvas_class, L"", WS_CHILD,
                                   0, 0, 1, 1, parent, nullptr, state.module, nullptr);
    if (!state.canvas) return false;
    // This canvas only receives messages from the game window in this process.
    DWORD pid{};
    const DWORD tid=GetWindowThreadProcessId(state.owner,&pid);
    if(!tid||pid!=GetCurrentProcessId())return false;
    state.input_hook = SetWindowsHookExW(WH_GETMESSAGE, input_hook, nullptr, tid);
    if (!state.input_hook || !SetTimer(state.canvas, 1, 16, nullptr) ||
        !SetWindowSubclass(parent, parent_proc, subclass_id, 0)) return false;
    const auto style = GetWindowLongPtrW(parent, GWL_STYLE);
    state.added_clip = !(style & WS_CLIPCHILDREN);
    if (state.added_clip) SetWindowLongPtrW(parent, GWL_STYLE, style | WS_CLIPCHILDREN);
    layout();
    report("WuWaLive: full F11 UI attached; private CPU renderer, native child canvas");
    return true;
}

void standalone_release_focus(bool closing=false) {
    standalone.input_active.store(false, std::memory_order_release);
    standalone.wants_text.store(false, std::memory_order_release);
    { std::scoped_lock lock(standalone.input_mutex); standalone.input_queue.clear(); }
    std::scoped_lock rlock(state.renderer_mutex);
    wuwa_live_embedded::focus(state.renderer, false);
    if(closing)wuwa_live_embedded::close_preview(state.renderer);
}

void standalone_sync_ime() {
    const HWND owner = standalone.game_hwnd.load(std::memory_order_acquire);
    const HWND win = standalone.window.load(std::memory_order_acquire);
    if (!standalone.input_active.load(std::memory_order_acquire) || !owner || !win || GetForegroundWindow() != owner) return;
    float x{}, y{};
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if (!wuwa_live_embedded::caret(state.renderer, x, y)) return;
    }
    POINT p{static_cast<LONG>(x * standalone.scale), static_cast<LONG>(y * standalone.scale)};
    MapWindowPoints(win, owner, &p, 1);
    if (const auto context = ImmGetContext(owner)) {
        COMPOSITIONFORM composition{};
        composition.dwStyle = CFS_POINT;
        composition.ptCurrentPos = p;
        ImmSetCompositionWindow(context, &composition);
        CANDIDATEFORM candidate{};
        candidate.dwStyle = CFS_CANDIDATEPOS;
        candidate.ptCurrentPos = {p.x, p.y + 22};
        ImmSetCandidateWindow(context, &candidate);
        ImmReleaseContext(owner, context);
    }
}

void standalone_drain_input() {
    std::deque<MSG> events;
    { std::scoped_lock lock(standalone.input_mutex); events.swap(standalone.input_queue); }
    if (events.empty()) return;
    for (const auto& event : events) {
        using namespace wuwa_live_embedded;
        if (event.message == WM_CHAR) character(state.renderer, static_cast<wchar_t>(event.wParam));
        else if (event.message == WM_MOUSEWHEEL)
            mouse_wheel(state.renderer, static_cast<float>(GET_WHEEL_DELTA_WPARAM(event.wParam)) / WHEEL_DELTA);
        else if (event.message == WM_KEYDOWN || event.message == WM_KEYUP ||
                 event.message == WM_SYSKEYDOWN || event.message == WM_SYSKEYUP)
            key(state.renderer, static_cast<unsigned>(event.wParam), event.message == WM_KEYDOWN || event.message == WM_SYSKEYDOWN);
    }
    standalone.dirty = true;
    standalone.urgent = true;
}

LRESULT CALLBACK standalone_input_hook_proc(int code, WPARAM removed, LPARAM data) {
    if (code >= 0 && removed == PM_REMOVE && !state.stopping.load(std::memory_order_acquire) &&
        standalone.shown.load(std::memory_order_acquire)) {
        auto& message = *reinterpret_cast<MSG*>(data);
        const HWND owner = standalone.game_hwnd.load(std::memory_order_acquire);
        const HWND win = standalone.window.load(std::memory_order_acquire);
        if (owner && win && message.hwnd == owner && GetForegroundWindow() == owner) {
            const bool is_photo = standalone.photo_mode.load(std::memory_order_acquire);
            const bool raw_input = message.message == WM_INPUT && message.lParam;
            if (raw_input) {
                RAWINPUT raw{};
                UINT sz = sizeof(raw);
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(message.lParam), RID_INPUT, &raw, &sz, sizeof(RAWINPUTHEADER)) != UINT(-1) &&
                    sz >= sizeof(RAWINPUTHEADER) && raw.header.dwType == RIM_TYPEMOUSE) {
                    const USHORT flags = raw.data.mouse.usButtonFlags;
                    POINT screen{};
                    if (real_cursor_pos(screen) && WindowFromPoint(screen) == win) {
                        if (flags & RI_MOUSE_WHEEL) {
                            const SHORT delta = static_cast<SHORT>(raw.data.mouse.usButtonData);
                            if (delta != 0) {
                                standalone.last_raw_wheel_ms.store(GetTickCount64(), std::memory_order_release);
                                std::scoped_lock lock(standalone.input_mutex);
                                standalone.input_queue.push_back(MSG{win, WM_MOUSEWHEEL, MAKEWPARAM(0, delta), MAKELPARAM(screen.x, screen.y)});
                            }
                            message.message = WM_NULL;
                        } else if (flags & (RI_MOUSE_RIGHT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_UP |
                                            RI_MOUSE_MIDDLE_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_UP)) {
                            message.message = WM_NULL;
                        }
                    }
                }
            }
            if (!is_photo && (raw_input ||
                (message.message >= WM_MOUSEFIRST && message.message <= WM_MOUSELAST && message.message != WM_MOUSEWHEEL))) {
                if (raw_input && GET_RAWINPUT_CODE_WPARAM(message.wParam) == RIM_INPUT)
                    DefWindowProcW(owner, WM_INPUT, message.wParam, message.lParam);
                message.message = WM_NULL;
            }
            if (message.message == WM_MOUSEWHEEL) {
                const POINT point{GET_X_LPARAM(message.lParam), GET_Y_LPARAM(message.lParam)};
                if (WindowFromPoint(point) == win) {
                    if (GetTickCount64() - standalone.last_raw_wheel_ms.load(std::memory_order_acquire) >= 35) {
                        std::scoped_lock lock(standalone.input_mutex);
                        standalone.input_queue.push_back(message);
                    }
                    message.message = WM_NULL;
                }
            }
            if (!is_photo && message.message == WM_MOUSEWHEEL) message.message = WM_NULL;
            if (is_photo && (message.message == WM_LBUTTONDOWN || message.message == WM_RBUTTONDOWN || message.message == WM_MBUTTONDOWN)) {
                if (standalone.input_active.load(std::memory_order_acquire) || standalone.wants_text.load(std::memory_order_acquire)) {
                    standalone.input_active.store(false, std::memory_order_release);
                    standalone.wants_text.store(false, std::memory_order_release);
                    standalone.dirty = true;
                }
            }
            const bool capture_keys = is_photo
                ? standalone.wants_text.load(std::memory_order_acquire)
                : standalone.input_active.load(std::memory_order_acquire);
            const bool keyboard = message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST;
            if (keyboard) {
                if (message.wParam == VK_ESCAPE && (message.message == WM_KEYDOWN || message.message == WM_KEYUP)) {
                    if (message.message == WM_KEYDOWN && !(message.lParam & (1LL << 30)))
                        PostMessageW(win, WM_CLOSE, 0, 0);
                    message.message = WM_NULL;
                } else if (!is_photo && (message.message == WM_KEYDOWN || message.message == WM_KEYUP) &&
                           (message.wParam == VK_F11 ||
                            message.wParam == static_cast<WPARAM>(wuwa_live_settings::store.get().toggle_vk))) {
                    // ReShade still owns the configurable standalone toggle.
                    return CallNextHookEx(nullptr, code, removed, data);
                } else if (capture_keys) {
                    if (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) TranslateMessage(&message);
                    std::scoped_lock lock(standalone.input_mutex);
                    standalone.input_queue.push_back(message);
                    message.message = WM_NULL;
                } else if (!is_photo && message.message != WM_KEYUP && message.message != WM_SYSKEYUP) {
                    message.message = WM_NULL;
                }
            } else if (capture_keys &&
                       message.message == WM_IME_COMPOSITION && (message.lParam & GCS_RESULTSTR)) {
                if (const auto context = ImmGetContext(message.hwnd)) {
                    const auto bytes = ImmGetCompositionStringW(context, GCS_RESULTSTR, nullptr, 0);
                    if (bytes > 0) {
                        std::wstring text(static_cast<std::size_t>(bytes) / sizeof(wchar_t), L'\0');
                        ImmGetCompositionStringW(context, GCS_RESULTSTR, text.data(), static_cast<DWORD>(bytes));
                        std::scoped_lock lock(standalone.input_mutex);
                        for (const auto ch : text) {
                            MSG typed{}; typed.hwnd = message.hwnd; typed.message = WM_CHAR;
                            typed.wParam = static_cast<WPARAM>(ch); standalone.input_queue.push_back(typed);
                        }
                        message.message = WM_NULL;
                    }
                    ImmReleaseContext(owner, context);
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, removed, data);
}

void standalone_unhook_input() {
    if (standalone.input_hook) {
        UnhookWindowsHookEx(standalone.input_hook);
        standalone.input_hook = nullptr;
        standalone.hooked_thread = 0;
    }
}

void standalone_ensure_input_hook() {
    const HWND owner = standalone.game_hwnd.load(std::memory_order_acquire);
    DWORD pid{};
    const DWORD tid = owner ? GetWindowThreadProcessId(owner, &pid) : 0;
    if (!tid || pid != GetCurrentProcessId()) { standalone_unhook_input(); return; }
    if (standalone.input_hook && standalone.hooked_thread == tid) return;
    standalone_unhook_input();
    standalone.input_hook = SetWindowsHookExW(WH_GETMESSAGE, standalone_input_hook_proc, nullptr, tid);
    if (standalone.input_hook) standalone.hooked_thread = tid;
}

void standalone_fit_content(HWND win) {
    const HWND owner = standalone.game_hwnd.load(std::memory_order_acquire);
    const bool is_photo = standalone.photo_mode.load(std::memory_order_acquire);
    const HMONITOR mon = MonitorFromWindow((owner && IsWindow(owner)) ? owner : win, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(mon, &info)) return;
    const auto& work = info.rcWork;
    RECT owner_rect{};
    const bool has_owner = owner && IsWindow(owner) && GetWindowRect(owner, &owner_rect);
    const int owner_w = has_owner ? (std::max)(640, static_cast<int>(owner_rect.right - owner_rect.left)) : static_cast<int>(work.right - work.left);
    const int owner_h = has_owner ? (std::max)(480, static_cast<int>(owner_rect.bottom - owner_rect.top)) : static_cast<int>(work.bottom - work.top);

    int custom_w = 0;
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if (state.renderer) custom_w = wuwa_live_embedded::preferred_width(state.renderer);
    }
    const float base_w = custom_w > 0 ? static_cast<float>(custom_w) : (is_photo ? 440.f : 480.f);
    const int max_w = (std::max)(320, static_cast<int>(work.right - work.left) - 32);
    const int max_h = (is_photo && custom_w <= 0)
        ? (std::max)(240, static_cast<int>(std::lround(owner_h * 0.74f)))
        : (std::max)(120, static_cast<int>(work.bottom - work.top) - 32);
    const float scale = is_photo
        ? (std::min)(std::clamp(static_cast<float>(owner_h) / 1080.f, 0.85f, 1.65f), static_cast<float>(max_w) / base_w)
        : (std::min)(4.f / 3.f, static_cast<float>(max_w) / base_w);
    const bool editor=custom_w>=940&&!standalone.collapsed;
    const int width=editor?editor_width(custom_w,work.right-work.left):
        (std::max)(1,static_cast<int>(std::lround(base_w*scale)));
    int pref = static_cast<int>(std::ceil(560.f * scale));
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if (state.renderer) {
            const int measured = wuwa_live_embedded::preferred_height(state.renderer);
            if (measured > 0) pref = measured;
        }
    }
    const float collapsed_h = is_photo ? 43.f : 47.f;
    const int min_h = standalone.collapsed
        ? static_cast<int>(std::ceil(collapsed_h * scale))
        : static_cast<int>(std::ceil((is_photo ? 380.f : 420.f) * scale));
    const int height=editor?(work.bottom-work.top)*(custom_w==940?70:custom_w==1440?100:90)/100:std::clamp(pref,(std::min)(min_h,max_h),max_h);

    int x = is_photo ? standalone.photo_pos.x : standalone.pos.x;
    int y = is_photo ? standalone.photo_pos.y : standalone.pos.y;
    if (is_photo) {
        if (!standalone.photo_positioned) {
            if (has_owner) {
                x = owner_rect.left + static_cast<int>(std::lround(owner_w * 0.022f));
                y = owner_rect.top + static_cast<int>(std::lround(owner_h * 0.095f));
            } else {
                x = work.left + 28;
                y = work.top + 96;
            }
            standalone.photo_positioned = true;
        }
    } else if (!standalone.positioned) {
        if (has_owner) {
            x = owner_rect.right - width - 24;
            y = owner_rect.top + 56;
        } else {
            x = work.right - width - 24;
            y = work.top + 56;
        }
        standalone.positioned = true;
    }
    x = std::clamp(x, static_cast<int>(work.left), (std::max)(static_cast<int>(work.left), static_cast<int>(work.right) - width));
    y = std::clamp(y, static_cast<int>(work.top), (std::max)(static_cast<int>(work.top), static_cast<int>(work.bottom) - height));
    if(editor){
        if(standalone.editorSize!=custom_w)standalone.editorPos={work.right-width,work.top};
        standalone.editorSize=custom_w;
        x=std::clamp(int(standalone.editorPos.x),int(work.left),int(work.right)-width);
        y=std::clamp(int(standalone.editorPos.y),int(work.top),int(work.bottom)-height);
    }else{
        if(standalone.editorSize)standalone_release_focus();
        standalone.editorSize=0;
    }
    if(editor)standalone.editorPos={x,y};
    else if (is_photo) standalone.photo_pos = {x, y};
    else standalone.pos = {x, y};
    standalone.width = width;
    standalone.height = height;
    standalone.scale = static_cast<float>(width) / base_w;

    if (is_photo && (standalone.rgn_w != width || standalone.rgn_h != height)) {
        const int radius = static_cast<int>(std::lround(16.f * scale));
        SetWindowRgn(win, CreateRoundRectRgn(0, 0, width + 1, height + 1, radius, radius), TRUE);
        standalone.rgn_w = width;
        standalone.rgn_h = height;
    }

    RECT cur{};
    if (GetWindowRect(win, &cur) && cur.left == x && cur.top == y &&
        cur.right - cur.left == width && cur.bottom - cur.top == height) return;
    SetWindowPos(win, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
    standalone.dirty = true;
    standalone.urgent = true;
}

void standalone_frame(HWND win) {
    const bool is_photo = standalone.photo_mode.load(std::memory_order_acquire);
    if (state.stopping.load(std::memory_order_acquire) || !standalone.shown.load(std::memory_order_acquire)) return;
    if (is_photo ? visible() : (state.parent.load(std::memory_order_acquire) != nullptr)) return;
    if (standalone.width <= 0 || standalone.height <= 0) standalone_fit_content(win);
    std::array<char, 32> hint{};
    {
        std::scoped_lock lock(standalone.config_mutex);
        hint = standalone.hotkey_hint;
    }
    bool drawn = false;
    wuwa_live_embedded::Action action = wuwa_live_embedded::Action::none;
    {
        std::scoped_lock rlock(state.renderer_mutex);
        if (!state.renderer) return;
        standalone_drain_input();
        if (standalone.urgent) standalone.settling = 2;
        standalone.urgent = false;
        const int lw = standalone.width;
        const int lh = standalone.height;
        wuwa_live_embedded::set_hotkey_hint(state.renderer, hint.data());
        drawn = wuwa_live_embedded::draw_mode(state.renderer, lw, lh,
            standalone.language.load(std::memory_order_acquire), standalone.scale,
            is_photo ? wuwa_live_embedded::DrawMode::photo : wuwa_live_embedded::DrawMode::standalone);
        if (drawn) {
            standalone.frame_width = lw;
            standalone.frame_height = lh;
            ++standalone.frame_gen;
            standalone.last_draw = GetTickCount64();
            standalone.dirty = false;
            if (standalone.settling) --standalone.settling;
            standalone.wants_text.store(wuwa_live_embedded::wants_text(state.renderer), std::memory_order_release);
            action = wuwa_live_embedded::consume_action(state.renderer);
        }
    }
    if (drawn) {
        standalone_sync_ime();
        InvalidateRect(win, nullptr, FALSE);
        if (action == wuwa_live_embedded::Action::collapse) standalone.collapsed = !standalone.collapsed;
        standalone_fit_content(win);
        if ((!is_photo && wuwa_live_state::bus.consume_start_appreciation()) || action == wuwa_live_embedded::Action::close) {
            PostMessageW(win, WM_CLOSE, 0, 0);
        }
    }
}

void standalone_apply_window_style(HWND win, bool is_photo) {
    if (standalone.styled_photo == is_photo) return;
    standalone.styled_photo = is_photo;
    const LONG_PTR style = GetWindowLongPtrW(win, GWL_STYLE);
    const LONG_PTR ex = GetWindowLongPtrW(win, GWL_EXSTYLE);
    if (is_photo) {
        SetWindowLongPtrW(win, GWL_STYLE, style & ~WS_BORDER);
        SetWindowLongPtrW(win, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        SetLayeredWindowAttributes(win, 0, 234, LWA_ALPHA);
        standalone.rgn_w = standalone.rgn_h = 0;
    } else {
        SetWindowLongPtrW(win, GWL_STYLE, style | WS_BORDER);
        SetWindowLongPtrW(win, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
        SetWindowRgn(win, nullptr, TRUE);
        standalone.rgn_w = standalone.rgn_h = 0;
    }
    SetWindowPos(win, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void standalone_apply_show(HWND win, bool want) {
    const bool is_photo = standalone.photo_mode.load(std::memory_order_acquire);
    const bool blocked_by_host = is_photo ? visible() : (state.parent.load(std::memory_order_acquire) != nullptr);
    if (want && (state.stopping.load(std::memory_order_acquire) ||
                 blocked_by_host ||
                 state.failed.load(std::memory_order_acquire))) {
        want = false;
    }
    const bool was = standalone.shown.load(std::memory_order_acquire);
    if (was == want) {
        if (want) standalone_apply_window_style(win, is_photo);
        return;
    }
    standalone.shown.store(want, std::memory_order_release);
    if (want) {
        standalone_apply_window_style(win, is_photo);
        if (!is_photo) {
            wuwa_live_state::bus.standalone_cursor_wanted.store(true, std::memory_order_release);
            ClipCursor(nullptr);
            while (ShowCursor(TRUE) < 0 && standalone.added_cursor_shows < 16) ++standalone.added_cursor_shows;
            standalone_ensure_input_hook();
            if (!standalone.input_hook) {
                report("WuWaLive: standalone input registration failed; falling back to overlay");
                standalone.failed.store(true, std::memory_order_release);
                standalone_apply_show(win,false);
                return;
            }
        } else {
            // Photo Mode keeps zero hooks on the game thread so native camera/UI/gamepad/Esc stay 100% untouched.
            standalone_unhook_input();
        }
        standalone_fit_content(win);
        ShowWindow(win, SW_SHOWNOACTIVATE);
        SetWindowPos(win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        standalone.dirty = true;
        standalone.urgent = true;
        standalone_frame(win);
    } else {
        if (standalone.moving) { standalone.moving = false; if (GetCapture() == win) ReleaseCapture(); }
        standalone_unhook_input();
        standalone_release_focus(!is_photo && !visible());
        standalone.surface.reset();
        ShowWindow(win, SW_HIDE);
        while (standalone.added_cursor_shows > 0) { ShowCursor(FALSE); --standalone.added_cursor_shows; }
        wuwa_live_state::bus.standalone_cursor_wanted.store(false, std::memory_order_release);
    }
}

LRESULT CALLBACK standalone_proc(HWND win, UINT message, WPARAM key, LPARAM data) {
    using namespace wuwa_live_embedded;
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
        return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT p{};
        const auto dc = message == WM_PAINT ? BeginPaint(win, &p) : reinterpret_cast<HDC>(key);
        standalone.surface.present(dc, state.renderer_mutex, state.renderer,
            standalone.frame_width, standalone.frame_height, standalone.frame_gen,
            message == WM_PAINT ? &p.rcPaint : nullptr);
        if (message == WM_PAINT) EndPaint(win, &p);
        return 0;
    }
    case standalone_sync_message:
        standalone_apply_show(win, standalone.desired_open.load(std::memory_order_acquire));
        return 0;
    case standalone_quit_message:
        standalone_apply_show(win, false);
        DestroyWindow(win);
        return 0;
    case WM_CLOSE:
        standalone.desired_open.store(false, std::memory_order_release);
        if (standalone.photo_mode.load(std::memory_order_acquire))
            standalone.photo_close_requested.store(true, std::memory_order_release);
        else
            standalone.close_requested.store(true, std::memory_order_release);
        standalone_apply_show(win, false);
        return 0;
    case WM_TIMER: {
        const bool is_photo = standalone.photo_mode.load(std::memory_order_acquire);
        const bool want = standalone.desired_open.load(std::memory_order_acquire) &&
                          (is_photo ? !visible() : (state.parent.load(std::memory_order_acquire) == nullptr));
        if (want != standalone.shown.load(std::memory_order_acquire)) {
            standalone_apply_show(win, want);
            return 0;
        }
        if (!standalone.shown.load(std::memory_order_acquire)) return 0;
        const HWND owner = standalone.game_hwnd.load(std::memory_order_acquire);
        if (owner && IsWindow(owner)) {
            const HWND fg = GetForegroundWindow();
            // The picker can minimize a fullscreen owner. Its process may exit
            // before Windows gives focus back. Neither event means "close F11".
            static bool behindPicker = false;
            const bool picking=!is_photo && wuwa_live_state::mmd_picker_open.load();
            const bool away=IsIconic(owner) || (fg && fg != owner && fg != win);
            if (picking || (behindPicker && !is_photo && (away || !fg))) {
                if (!behindPicker) {
                    standalone_release_focus();
                    SetWindowPos(win, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    behindPicker = true;
                }
                if (!picking || IsIconic(owner)) ShowWindow(win, SW_HIDE);
                return 0;
            }
            if (behindPicker) {
                behindPicker = false;
                SetWindowPos(win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                standalone.dirty=true;
            }
            if (away) {
                standalone.desired_open.store(false, std::memory_order_release);
                if (is_photo) standalone.photo_close_requested.store(true, std::memory_order_release);
                else standalone.close_requested.store(true, std::memory_order_release);
                standalone_apply_show(win, false);
                return 0;
            }
        }
        if (!is_photo) {
            RECT clip{}, wrect{};
            if (GetClipCursor(&clip) && GetWindowRect(win, &wrect)) {
                const bool tiny = (clip.right - clip.left < 200 || clip.bottom - clip.top < 200);
                const bool excludes_panel = (wrect.left < clip.left || wrect.top < clip.top ||
                                             wrect.right > clip.right || wrect.bottom > clip.bottom);
                if (tiny || excludes_panel) ClipCursor(nullptr);
            }
        }
        if (standalone.input_active.load(std::memory_order_acquire) && owner && GetForegroundWindow() != owner)
            standalone_release_focus();
        const auto stageMs = (!is_photo ? wuwa_live_preview::stage_refresh_ms.load(std::memory_order_relaxed) : 0u);
        if ((!is_photo && wuwa_live_preview::first_frame.exchange(false)) || standalone.dirty || standalone.settling || GetTickCount64() - standalone.last_draw >= (stageMs ? stageMs : 250))
            standalone_frame(win);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (standalone.moving) {
            POINT pt{GET_X_LPARAM(data), GET_Y_LPARAM(data)};
            if (ClientToScreen(win, &pt)) {
                if (standalone.photo_mode.load(std::memory_order_acquire)) {
                    standalone.photo_pos = {pt.x - standalone.move_grab.x, pt.y - standalone.move_grab.y};
                    standalone.photo_positioned = true;
                } else {
                    if(standalone.editorSize==1440){
                        const auto dx=pt.x-standalone.editorPos.x-standalone.move_grab.x;
                        const auto dy=pt.y-standalone.editorPos.y-standalone.move_grab.y;
                        if(std::abs(dx)<GetSystemMetrics(SM_CXDRAG)&&std::abs(dy)<GetSystemMetrics(SM_CYDRAG))return 0;
                        const int wide=editor_width(1180,standalone.width);
                        standalone.move_grab.x=MulDiv(standalone.move_grab.x,wide,standalone.width);
                        std::scoped_lock rlock(state.renderer_mutex);
                        wuwa_live_embedded::restore_editor(state.renderer);
                        standalone.editorSize=1180;
                    }
                    auto& position=standalone.editorSize?standalone.editorPos:standalone.pos;
                    position={pt.x-standalone.move_grab.x,pt.y-standalone.move_grab.y};
                    standalone.positioned = true;
                }
                standalone_fit_content(win);
            }
            return 0;
        }
        {
            std::scoped_lock rlock(state.renderer_mutex);
            mouse_move(state.renderer, GET_X_LPARAM(data) / standalone.scale, GET_Y_LPARAM(data) / standalone.scale);
        }
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, win, 0};
        TrackMouseEvent(&track);
        standalone.dirty = true;
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!standalone.moving && GetCapture()!=win) {
            std::scoped_lock rlock(state.renderer_mutex);
            mouse_move(state.renderer, -FLT_MAX, -FLT_MAX);
            for (int button = 0; button < 3; ++button) mouse_button(state.renderer, button, false);
            standalone.dirty = true;
        }
        return 0;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: {
        const bool down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN;
        const int button = message == WM_LBUTTONDOWN || message == WM_LBUTTONUP ? 0 :
                           message == WM_RBUTTONDOWN || message == WM_RBUTTONUP ? 1 : 2;
        const float lx = GET_X_LPARAM(data) / standalone.scale;
        const float ly = GET_Y_LPARAM(data) / standalone.scale;
        const bool is_photo = standalone.photo_mode.load(std::memory_order_acquire);
        const float drag_h = is_photo ? 42.f : 47.f;
        const float logical_w = standalone.scale > 0.1f ? (standalone.width / standalone.scale) : (is_photo ? 440.f : 480.f);
        const float drag_w = (std::max)(200.f, logical_w - 86.f);
        if (message == WM_LBUTTONDOWN && ly >= 0.f && ly < drag_h && lx >= 0.f && lx < drag_w) {
            POINT start{GET_X_LPARAM(data), GET_Y_LPARAM(data)};
            RECT bounds{};
            if (ClientToScreen(win, &start) && GetWindowRect(win, &bounds)) {
                standalone.moving = true;
                standalone.move_grab = {start.x - bounds.left, start.y - bounds.top};
                SetCapture(win);
            }
            return 0;
        }
        if (message == WM_LBUTTONUP && standalone.moving) {
            standalone.moving = false;
            if (GetCapture() == win) ReleaseCapture();
            return 0;
        }
        if (down) {
            standalone.input_active.store(true, std::memory_order_release);
            std::scoped_lock rlock(state.renderer_mutex);
            focus(state.renderer, true);
        }
        if(down)SetCapture(win);
        {
            std::scoped_lock rlock(state.renderer_mutex);
            mouse_move(state.renderer, lx, ly);
            mouse_button(state.renderer, button, down);
        }
        if(!down&&!(key&(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON))&&GetCapture()==win)ReleaseCapture();
        standalone.dirty = true;
        standalone.urgent = true;
        return 0;
    }
    case WM_CAPTURECHANGED:
        standalone.moving = false;
        {
            std::scoped_lock rlock(state.renderer_mutex);
            for (int button = 0; button < 3; ++button) mouse_button(state.renderer, button, false);
        }
        standalone.dirty = true;
        standalone.urgent = true;
        return 0;
    case WM_MOUSEWHEEL: {
        std::scoped_lock rlock(state.renderer_mutex);
        mouse_wheel(state.renderer, static_cast<float>(GET_WHEEL_DELTA_WPARAM(key)) / WHEEL_DELTA);
        standalone.dirty = true;
        standalone.urgent = true;
        return 0;
    }
    case WM_NCDESTROY:
        KillTimer(win, 1);
        standalone.surface.reset();
        standalone_unhook_input();
        standalone.window.store(nullptr, std::memory_order_release);
        PostQuitMessage(0);
        break;
    }
    return DefWindowProcW(win, message, key, data);
}

DWORD WINAPI standalone_thread_proc(LPVOID) {
    WNDCLASSW wc{};
    wc.hInstance = state.module;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpfnWndProc = standalone_proc;
    wc.lpszClassName = standalone_class;
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        standalone.failed.store(true, std::memory_order_release);
        return 0;
    }
    HWND win = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        standalone_class, L"WuWaLive", WS_POPUP | WS_BORDER,
        0, 0, 640, 560, nullptr, nullptr, state.module, nullptr);
    if (!win) {
        standalone.failed.store(true, std::memory_order_release);
        return 0;
    }
    standalone.window.store(win, std::memory_order_release);
    SetTimer(win, 1, 16, nullptr);
    PostMessageW(win, standalone_sync_message, 0, 0);
    report("WuWaLive: standalone native Win32 window ready; private CPU renderer");
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
} // namespace

void prepare() {
    HMODULE module{};std::wstring profiles;
    {
        std::scoped_lock lock(state.admission);
        if(state.stopping||state.renderer||state.failed)return;
        module=state.module;profiles=state.profiles;
    }
    const auto renderer=wuwa_live_embedded::create(module,profiles.c_str());
    std::scoped_lock lock(state.admission);
    if(state.stopping){wuwa_live_embedded::destroy(renderer);return;}
    state.renderer=renderer;
    if (!renderer) fail("F11_RENDERER_INIT_FAILED", wuwa_live_embedded::last_error(nullptr));
    else report(wuwa_live_embedded::font_metrics(renderer));
}
void configure(HMODULE module, const wchar_t* profile_root, Log log) {
    state.module = module;
    state.profiles = profile_root ? profile_root : L"";
    state.log = log;
    state.stopping = false;
}
Touch touch(std::uint32_t language, Failure& failure) {
    std::scoped_lock lock(state.admission);
    if (state.stopping) return Touch::no_host;
    HWND parent = state.parent;
    if (!parent) EnumThreadWindows(GetCurrentThreadId(), find_parent, reinterpret_cast<LPARAM>(&parent));
    if (!parent) return Touch::no_host; // Headless ABI tests have no native F11 window.
    state.language = language;
    state.seen = true;
    if (!state.renderer && !state.failed) return Touch::preparing;
    if (!state.canvas && !state.failed) {
        standalone_sync(nullptr, false, language, nullptr);
        if (!attach(parent)) {
            const DWORD error = GetLastError();
            detach(parent);
            char detail[48];
            std::snprintf(detail, sizeof(detail), "Win32 error %lu", error);
            fail("F11_CANVAS_ATTACH_FAILED", detail);
        } else show(true);
    }
    if (!state.failed.load(std::memory_order_acquire)) return Touch::ready;
    failure = state.failure;
    return Touch::failed;
}
bool visible() {
    const auto canvas = state.canvas.load();
    return canvas && IsWindowVisible(canvas);
}
void forward_pointer(HWND game,bool right,short wheel,bool middle) {
    const HWND canvas=state.canvas.load();
    if(!canvas || !IsWindowVisible(canvas) || GetForegroundWindow()!=game){
        forwarded_right.store(false,std::memory_order_release);
        forwarded_middle.store(false,std::memory_order_release);
        return;
    }
    POINT screen{};
    RECT bounds{};
    if(!real_cursor_pos(screen)||!GetWindowRect(canvas,&bounds))return;
    const bool inside=PtInRect(&bounds,screen)!=FALSE;
    const bool prev_right=forwarded_right.exchange(right,std::memory_order_acq_rel);
    const bool prev_middle=forwarded_middle.exchange(middle,std::memory_order_acq_rel);
    const bool held_r=state.right_held.load(std::memory_order_acquire);
    const bool held_m=state.middle_held.load(std::memory_order_acquire);
    if(!inside&&!held_r&&!held_m)return;
    const LPARAM pos=MAKELPARAM(screen.x-bounds.left,screen.y-bounds.top);
    const auto now=GetTickCount64();
    std::scoped_lock lock(state.input_mutex);
    // Only forward edges of ReShade's own button signals so we never
    // synthesize a fake UP while canvas_proc / input_hook owns the press.
    if(right && !prev_right && !held_r && inside)
        state.input_queue.push_back(MSG{canvas,WM_RBUTTONDOWN,0,pos});
    else if(!right && prev_right && held_r)
        state.input_queue.push_back(MSG{canvas,WM_RBUTTONUP,0,pos});
    if(middle && !prev_middle && !held_m && inside)
        state.input_queue.push_back(MSG{canvas,WM_MBUTTONDOWN,0,pos});
    else if(!middle && prev_middle && held_m)
        state.input_queue.push_back(MSG{canvas,WM_MBUTTONUP,0,pos});
    if(inside&&wheel&&now-state.last_raw_wheel_ms.load()>=35){
        const int delta=std::abs(int(wheel))<WHEEL_DELTA?int(wheel)*WHEEL_DELTA:int(wheel);
        state.input_queue.push_back(MSG{canvas,WM_MOUSEWHEEL,MAKEWPARAM(0,delta),pos});
    }
}
bool standalone_sync(HWND game_hwnd, bool open, std::uint32_t language, const char* hotkey_hint) {
    if (state.stopping.load(std::memory_order_acquire) || state.failed.load(std::memory_order_acquire) ||
        standalone.failed.load(std::memory_order_acquire)) {
        wuwa_live_state::bus.standalone_cursor_wanted.store(false, std::memory_order_release);
        return false;
    }
    if (open) standalone.photo_mode.store(false, std::memory_order_release);
    else if (standalone.photo_mode.load(std::memory_order_acquire)) return true;
    if (game_hwnd) standalone.game_hwnd.store(game_hwnd, std::memory_order_release);
    standalone.language.store(language, std::memory_order_release);
    if (hotkey_hint && *hotkey_hint) {
        std::scoped_lock lock(standalone.config_mutex);
        std::snprintf(standalone.hotkey_hint.data(), standalone.hotkey_hint.size(), "%s", hotkey_hint);
    }
    const bool prev_desired = standalone.desired_open.exchange(open, std::memory_order_acq_rel);
    if (!open) {
        wuwa_live_state::bus.standalone_cursor_wanted.store(false, std::memory_order_release);
        if (const HWND win = standalone.window.load(std::memory_order_acquire); win && (prev_desired || standalone.shown.load(std::memory_order_acquire)))
            PostMessageW(win, standalone_sync_message, 0, 0);
        return true;
    }
    {
        std::scoped_lock lock(state.admission);
        if (!standalone.thread && !state.stopping.load(std::memory_order_acquire)) {
            if (!state.lifetime) {
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(&standalone_proc), &state.lifetime);
            }
            standalone.thread = CreateThread(nullptr, 0, standalone_thread_proc, nullptr, 0, nullptr);
            if (!standalone.thread) {
                standalone.failed.store(true, std::memory_order_release);
                return false;
            }
        }
    }
    if (const HWND win = standalone.window.load(std::memory_order_acquire); win && (!prev_desired || !standalone.shown.load(std::memory_order_acquire)))
        PostMessageW(win, standalone_sync_message, 0, 0);
    return true;
}
bool standalone_visible() {
    return standalone.shown.load(std::memory_order_acquire) && !standalone.photo_mode.load(std::memory_order_acquire);
}
bool standalone_consume_close() {
    return standalone.close_requested.exchange(false, std::memory_order_acq_rel);
}
bool photo_panel_sync(HWND game_hwnd, bool open, std::uint32_t language) {
    if (state.stopping.load(std::memory_order_acquire) || state.failed.load(std::memory_order_acquire) ||
        standalone.failed.load(std::memory_order_acquire)) {
        return false;
    }
    if (game_hwnd) standalone.game_hwnd.store(game_hwnd, std::memory_order_release);
    standalone.language.store(language, std::memory_order_release);
    if (!open) {
        if (!standalone.photo_mode.load(std::memory_order_acquire)) return true;
        const bool prev_desired = standalone.desired_open.exchange(false, std::memory_order_acq_rel);
        if (const HWND win = standalone.window.load(std::memory_order_acquire); win && (prev_desired || standalone.shown.load(std::memory_order_acquire)))
            PostMessageW(win, standalone_sync_message, 0, 0);
        return true;
    }
    if (visible()) return false;
    standalone.photo_mode.store(true, std::memory_order_release);
    const bool prev_desired = standalone.desired_open.exchange(true, std::memory_order_acq_rel);
    {
        std::scoped_lock lock(state.admission);
        if (!standalone.thread && !state.stopping.load(std::memory_order_acquire)) {
            if (!state.lifetime) {
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(&standalone_proc), &state.lifetime);
            }
            standalone.thread = CreateThread(nullptr, 0, standalone_thread_proc, nullptr, 0, nullptr);
            if (!standalone.thread) {
                standalone.failed.store(true, std::memory_order_release);
                return false;
            }
        }
    }
    if (const HWND win = standalone.window.load(std::memory_order_acquire); win && (!prev_desired || !standalone.shown.load(std::memory_order_acquire)))
        PostMessageW(win, standalone_sync_message, 0, 0);
    return true;
}
bool photo_panel_visible() {
    return standalone.shown.load(std::memory_order_acquire) && standalone.photo_mode.load(std::memory_order_acquire);
}
bool photo_panel_consume_close() {
    return standalone.photo_close_requested.exchange(false, std::memory_order_acq_rel);
}
void shutdown() {
    HWND parent{};
    HANDLE st_thread{};
    {
        std::scoped_lock lock(state.admission);
        state.stopping = true;
        parent = state.parent.load();
        st_thread = standalone.thread;
        standalone.thread = nullptr;
    }
    standalone.desired_open.store(false, std::memory_order_release);
    wuwa_live_state::bus.standalone_cursor_wanted.store(false, std::memory_order_release);
    bool standalone_stopped = true;
    if (st_thread) {
        if (const HWND win = standalone.window.load(std::memory_order_acquire))
            PostMessageW(win, standalone_quit_message, 0, 0);
        standalone_stopped = WaitForSingleObject(st_thread, 2000) == WAIT_OBJECT_0;
        if (standalone_stopped) {
            CloseHandle(st_thread);
            UnregisterClassW(standalone_class, state.module);
        }
    }
    bool detached = true;
    if (parent && IsWindow(parent)) {
        DWORD_PTR result{};
        detached = SendMessageTimeoutW(parent, detach_message, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &result) != 0;
    }
    if (detached && standalone_stopped && !state.parent) {
        { std::scoped_lock lock(state.admission); std::scoped_lock rlock(state.renderer_mutex); wuwa_live_embedded::destroy(state.renderer); state.renderer=nullptr; }
        UnregisterClassW(canvas_class, state.module);
        if (state.lifetime) { const auto reference = state.lifetime; state.lifetime = nullptr; FreeLibrary(reference); }
    } else report("WuWaLive: F11 thread did not detach; retaining module reference until process exit");
}
} // namespace wuwa_live_f11
