#include "WuWaLiveEmbeddedRenderer.hpp"

#include <imgui.h>
#include <imgui_internal.h>

// The panel probes these capabilities before using its full UI. Calls in this
// translation unit resolve to the private ImGui implementation linked below.
namespace {
struct PanelCapabilities {
    bool ImDrawList_AddImageRounded = true;
    bool GetWindowDrawList = true;
    bool InvisibleButton = true;
    bool GetItemRectMin = true;
    bool GetItemRectMax = true;
    bool CalcTextSize = true;
    bool PushStyleColor = true;
    bool PopStyleColor = true;
    bool BeginDisabled = true;
    bool EndDisabled = true;
    bool BeginChild = true;
    bool EndChild = true;
    bool PushStyleVar = true;
    bool Dummy = true;
};

const PanelCapabilities* imgui_function_table_instance() {
    static constexpr PanelCapabilities capabilities;
    return &capabilities;
}
} // namespace

#define WUWA_EMBEDDED_PREVIEW
#define wuwa_live_panel wuwa_live_embedded_panel
#define wuwa_live_standalone_ui wuwa_live_embedded_ui_adapter
#define wuwa_live_face wuwa_live_embedded_face
#define wuwa_live_ui wuwa_live_embedded_theme
#include "WuWaLivePanel.hpp"
#undef wuwa_live_ui
#undef wuwa_live_face
#undef wuwa_live_standalone_ui
#undef wuwa_live_panel
#include "PreviewGpu.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <emmintrin.h>
#include <filesystem>
#include <memory>
#include <map>
#include <stdexcept>

thread_local ImGuiContext* GImGui = nullptr;

namespace wuwa_live_embedded {
namespace {

constexpr int avatar_resource = 205;
constexpr std::uint32_t canvas = 0xff151b24;
thread_local std::array<char, 256> create_error{};

class ContextScope {
    ImGuiContext* previous_ = ImGui::GetCurrentContext();
public:
    explicit ContextScope(ImGuiContext* context) { ImGui::SetCurrentContext(context); }
    ~ContextScope() { ImGui::SetCurrentContext(previous_); }
};

struct Texture {
    const unsigned char* rgba{};
    int width{}, height{};
    bool alpha_only{};

    ImTextureID id() const { return reinterpret_cast<std::uintptr_t>(this); }
};

struct Color {
    float r, g, b, a;
};

Color vertex_color(ImU32 packed) {
    return {static_cast<float>((packed >> IM_COL32_R_SHIFT) & 255),
            static_cast<float>((packed >> IM_COL32_G_SHIFT) & 255),
            static_cast<float>((packed >> IM_COL32_B_SHIFT) & 255),
            static_cast<float>((packed >> IM_COL32_A_SHIFT) & 255)};
}

Color texture_color(const unsigned char* rgba) {
    return {static_cast<float>(rgba[0]), static_cast<float>(rgba[1]),
            static_cast<float>(rgba[2]), static_cast<float>(rgba[3])};
}

class TextureSampler {
    const unsigned char *top_left_, *top_right_, *bottom_left_, *bottom_right_;
    float x_, y_;
public:
    TextureSampler(const Texture& texture, float u, float v) {
        const float px = std::clamp(u * texture.width - 0.5f, 0.0f, static_cast<float>(texture.width - 1));
        const float py = std::clamp(v * texture.height - 0.5f, 0.0f, static_cast<float>(texture.height - 1));
        const int x = static_cast<int>(px), y = static_cast<int>(py);
        const auto pitch = static_cast<std::size_t>(texture.width) * 4;
        top_left_ = texture.rgba + static_cast<std::size_t>(y) * pitch + static_cast<std::size_t>(x) * 4;
        top_right_ = top_left_ + (x + 1 < texture.width ? 4 : 0);
        bottom_left_ = top_left_ + (y + 1 < texture.height ? pitch : 0);
        bottom_right_ = bottom_left_ + (top_right_ - top_left_);
        x_ = px - x;
        y_ = py - y;
    }

    float channel(int offset) const {
        return std::lerp(std::lerp(static_cast<float>(top_left_[offset]), static_cast<float>(top_right_[offset]), x_),
                         std::lerp(static_cast<float>(bottom_left_[offset]), static_cast<float>(bottom_right_[offset]), x_), y_);
    }
};

Color bilinear(const Texture& texture, float u, float v) {
    const TextureSampler sample(texture, u, v);
    if (texture.alpha_only) return {255.0f, 255.0f, 255.0f, sample.channel(3)};
    return {sample.channel(0), sample.channel(1), sample.channel(2), sample.channel(3)};
}

Color modulate(Color tint, Color texel) {
    constexpr float unit = 1.0f / 255.0f;
    return {tint.r * texel.r * unit, tint.g * texel.g * unit, tint.b * texel.b * unit, tint.a * texel.a * unit};
}

std::uint32_t pack_bgra(float r, float g, float b) {
    return 0xff000000u | (static_cast<std::uint32_t>(r + 0.5f) << 16)
                      | (static_cast<std::uint32_t>(g + 0.5f) << 8)
                      | static_cast<std::uint32_t>(b + 0.5f);
}

void blend(std::uint32_t& dst, Color src) {
    if (src.a <= 0.0f) return;
    if (src.a >= 254.999f) {
        dst = pack_bgra(src.r, src.g, src.b);
        return;
    }
    const float alpha = src.a / 255.0f;
    dst = pack_bgra(std::lerp(static_cast<float>((dst >> 16) & 255), src.r, alpha),
                    std::lerp(static_cast<float>((dst >> 8) & 255), src.g, alpha),
                    std::lerp(static_cast<float>(dst & 255), src.b, alpha));
}

struct Rect { int left, top, right, bottom; };

int pixel_bound(float value, int limit) {
    return static_cast<int>(std::clamp(std::ceil(value - 0.5f), 0.0f, static_cast<float>(limit)));
}

struct Edge {
    double x, y, constant;
    bool inclusive;

    Edge(const ImVec2& from, const ImVec2& to)
        : x(static_cast<double>(from.y) - to.y), y(static_cast<double>(to.x) - from.x),
          constant(static_cast<double>(from.x) * to.y - static_cast<double>(from.y) * to.x),
          inclusive(x > 0 || (x == 0 && y > 0)) {}

    double at(double px, double py) const { return (x * px + y * py) + constant; }
    bool contains(double distance) const { return distance > 0 || (distance == 0 && inclusive); }
};

template<class Paint>
void raster_pixels(std::uint32_t* pixels, int width, const Rect& rect,
                   const Edge& a, const Edge& b, const Edge& c, Paint paint) {
    // Long oblique grid and rig lines cover very few pixels of their bounds.
    // Intersect each scanline with the three half planes before testing coverage.
    const bool trim = (rect.right-rect.left)*(rect.bottom-rect.top)>4096;
    for (int y = rect.top; y < rect.bottom; ++y) {
        int left=rect.left,right=rect.right;
        if(trim){
            for(auto edge:{&a,&b,&c}){
                if(edge->x==0)continue;
                const double crossing=-edge->at(.5,y+.5)/edge->x;
                // Include a guard pixel on either side. Edge::contains owns ties.
                const int bound=int(std::clamp(crossing,double(rect.left),double(rect.right)));
                if(edge->x>0)left=std::max(left,bound);
                else right=std::min(right,bound+2);
            }
            if(left>=right)continue;
        }
        auto* row = pixels + static_cast<std::size_t>(y) * width;
        double wa = a.at(left + 0.5, y + 0.5);
        double wb = b.at(left + 0.5, y + 0.5);
        double wc = c.at(left + 0.5, y + 0.5);
        for (int x = left; x < right; ++x) {
            if (a.contains(wa) && b.contains(wb) && c.contains(wc)) paint(row[x], wa, wb, wc);
            wa += a.x;
            wb += b.x;
            wc += c.x;
        }
    }
}

inline std::uint32_t div255_round(std::uint32_t v) noexcept {
    const std::uint32_t t = v + 128u;
    return (t + (t >> 8)) >> 8;
}

inline void blend_solid_span(std::uint32_t* dst_row, int x0, int x1,
                             std::uint32_t sr, std::uint32_t sg, std::uint32_t sb, std::uint32_t inv_a) noexcept {
    int x = x0;
    if (x1 - x0 >= 4) {
        const __m128i zero = _mm_setzero_si128();
        const __m128i v_inv = _mm_set1_epi16(static_cast<short>(inv_a));
        const __m128i v_src = _mm_set_epi16(
            0, static_cast<short>(sr + 128u), static_cast<short>(sg + 128u), static_cast<short>(sb + 128u),
            0, static_cast<short>(sr + 128u), static_cast<short>(sg + 128u), static_cast<short>(sb + 128u));
        const __m128i v_alpha = _mm_set1_epi32(static_cast<int>(0xff000000u));
        for (; x + 4 <= x1; x += 4) {
            const __m128i px = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst_row + x));
            const __m128i lo = _mm_unpacklo_epi8(px, zero);
            const __m128i hi = _mm_unpackhi_epi8(px, zero);
            const __m128i t_lo = _mm_add_epi16(_mm_mullo_epi16(lo, v_inv), v_src);
            const __m128i t_hi = _mm_add_epi16(_mm_mullo_epi16(hi, v_inv), v_src);
            const __m128i r_lo = _mm_srli_epi16(_mm_add_epi16(t_lo, _mm_srli_epi16(t_lo, 8)), 8);
            const __m128i r_hi = _mm_srli_epi16(_mm_add_epi16(t_hi, _mm_srli_epi16(t_hi, 8)), 8);
            const __m128i out = _mm_or_si128(_mm_packus_epi16(r_lo, r_hi), v_alpha);
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst_row + x), out);
        }
    }
    for (; x < x1; ++x) {
        const std::uint32_t dst = dst_row[x];
        const std::uint32_t r = div255_round(sr + ((dst >> 16) & 255u) * inv_a);
        const std::uint32_t g = div255_round(sg + ((dst >> 8) & 255u) * inv_a);
        const std::uint32_t b = div255_round(sb + (dst & 255u) * inv_a);
        dst_row[x] = 0xff000000u | (r << 16) | (g << 8) | b;
    }
}

struct SpanEdge {
    const Edge* e;
    double inv_x;
    int dir;
    explicit SpanEdge(const Edge& edge) noexcept
        : e(&edge), inv_x(edge.x != 0.0 ? -1.0 / edge.x : 0.0), dir(edge.x > 0.0 ? 1 : (edge.x < 0.0 ? -1 : 0)) {}
};

inline bool compute_tri_span(const Rect& rect, const SpanEdge (&edges)[3], double py, int& x0, int& x1) noexcept {
    x0 = rect.left;
    x1 = rect.right;
    for (const SpanEdge& se : edges) {
        const Edge* e = se.e;
        const double base = e->at(0.5, py);
        if (se.dir == 0) {
            if (!e->contains(base)) return false;
        } else if (se.dir > 0) {
            int lo = static_cast<int>(std::clamp(base * se.inv_x, static_cast<double>(x0), static_cast<double>(x1)));
            while (lo > x0 && e->contains(e->x * static_cast<double>(lo - 1) + base)) --lo;
            while (lo < x1 && !e->contains(e->x * static_cast<double>(lo) + base)) ++lo;
            x0 = lo;
        } else {
            int hi = static_cast<int>(std::clamp(base * se.inv_x, static_cast<double>(x0), static_cast<double>(x1)));
            while (hi < x1 && e->contains(e->x * static_cast<double>(hi) + base)) ++hi;
            while (hi > x0 && !e->contains(e->x * static_cast<double>(hi - 1) + base)) --hi;
            x1 = hi;
        }
        if (x0 >= x1) return false;
    }
    return x0 < x1;
}

void raster_flat_spans(std::uint32_t* pixels, int width, const Rect& rect,
                       const Edge& e0, const Edge& e1, const Edge& e2, Color source) noexcept {
    if (source.a <= 0.0f) return;
    const bool opaque = source.a >= 254.999f;
    const std::uint32_t packed = opaque ? pack_bgra(source.r, source.g, source.b) : 0u;
    const std::uint32_t a = opaque ? 255u : static_cast<std::uint32_t>(std::clamp(source.a + 0.5f, 0.0f, 255.0f));
    if (!opaque && !a) return;
    const std::uint32_t inv_a = 255u - a;
    const std::uint32_t sr = opaque ? 0u : static_cast<std::uint32_t>(std::clamp(source.r + 0.5f, 0.0f, 255.0f)) * a;
    const std::uint32_t sg = opaque ? 0u : static_cast<std::uint32_t>(std::clamp(source.g + 0.5f, 0.0f, 255.0f)) * a;
    const std::uint32_t sb = opaque ? 0u : static_cast<std::uint32_t>(std::clamp(source.b + 0.5f, 0.0f, 255.0f)) * a;
    const SpanEdge edges[3]{SpanEdge(e0), SpanEdge(e1), SpanEdge(e2)};
    for (int y = rect.top; y < rect.bottom; ++y) {
        int x0, x1;
        if (!compute_tri_span(rect, edges, static_cast<double>(y) + 0.5, x0, x1)) continue;
        auto* row = pixels + static_cast<std::size_t>(y) * width;
        if (opaque) std::fill_n(row + x0, static_cast<std::size_t>(x1 - x0), packed);
        else blend_solid_span(row, x0, x1, sr, sg, sb, inv_a);
    }
}

void raster_shaded_spans(std::uint32_t* pixels, int width, const Rect& rect,
                         const Edge& e0, const Edge& e1, const Edge& e2, double reciprocal,
                         Color s0, Color s1, Color s2) noexcept {
    if (s0.a <= 0.0f && s1.a <= 0.0f && s2.a <= 0.0f) return;
    const SpanEdge edges[3]{SpanEdge(e0), SpanEdge(e1), SpanEdge(e2)};
    const float da_dx = static_cast<float>((s0.a * e0.x + s1.a * e1.x + s2.a * e2.x) * reciprocal);
    const bool same_rgb = (s0.r == s1.r && s0.r == s2.r && s0.g == s1.g && s0.g == s2.g && s0.b == s1.b && s0.b == s2.b);
    if (same_rgb) {
        const std::uint32_t tr = static_cast<std::uint32_t>(std::clamp(s0.r + 0.5f, 0.0f, 255.0f));
        const std::uint32_t tg = static_cast<std::uint32_t>(std::clamp(s0.g + 0.5f, 0.0f, 255.0f));
        const std::uint32_t tb = static_cast<std::uint32_t>(std::clamp(s0.b + 0.5f, 0.0f, 255.0f));
        const std::uint32_t opaque_packed = 0xff000000u | (tr << 16) | (tg << 8) | tb;
        for (int y = rect.top; y < rect.bottom; ++y) {
            const double py = static_cast<double>(y) + 0.5;
            int x0, x1;
            if (!compute_tri_span(rect, edges, py, x0, x1)) continue;
            const double px0 = static_cast<double>(x0) + 0.5;
            const float w0 = static_cast<float>(e0.at(px0, py) * reciprocal);
            const float w1 = static_cast<float>(e1.at(px0, py) * reciprocal);
            const float w2 = static_cast<float>(e2.at(px0, py) * reciprocal);
            float af = s0.a * w0 + s1.a * w1 + s2.a * w2;
            auto* row = pixels + static_cast<std::size_t>(y) * width;
            for (int x = x0; x < x1; ++x, af += da_dx) {
                if (af <= 0.5f) continue;
                const std::uint32_t a = af >= 254.5f ? 255u : static_cast<std::uint32_t>(af + 0.5f);
                if (a >= 255u) {
                    row[x] = opaque_packed;
                } else {
                    const std::uint32_t inv_a = 255u - a;
                    const std::uint32_t dst = row[x];
                    const std::uint32_t r = div255_round(tr * a + ((dst >> 16) & 255u) * inv_a);
                    const std::uint32_t g = div255_round(tg * a + ((dst >> 8) & 255u) * inv_a);
                    const std::uint32_t b = div255_round(tb * a + (dst & 255u) * inv_a);
                    row[x] = 0xff000000u | (r << 16) | (g << 8) | b;
                }
            }
        }
        return;
    }
    const float dr_dx = static_cast<float>((s0.r * e0.x + s1.r * e1.x + s2.r * e2.x) * reciprocal);
    const float dg_dx = static_cast<float>((s0.g * e0.x + s1.g * e1.x + s2.g * e2.x) * reciprocal);
    const float db_dx = static_cast<float>((s0.b * e0.x + s1.b * e1.x + s2.b * e2.x) * reciprocal);
    for (int y = rect.top; y < rect.bottom; ++y) {
        const double py = static_cast<double>(y) + 0.5;
        int x0, x1;
        if (!compute_tri_span(rect, edges, py, x0, x1)) continue;
        const double px0 = static_cast<double>(x0) + 0.5;
        const float w0 = static_cast<float>(e0.at(px0, py) * reciprocal);
        const float w1 = static_cast<float>(e1.at(px0, py) * reciprocal);
        const float w2 = static_cast<float>(e2.at(px0, py) * reciprocal);
        float rf = s0.r * w0 + s1.r * w1 + s2.r * w2;
        float gf = s0.g * w0 + s1.g * w1 + s2.g * w2;
        float bf = s0.b * w0 + s1.b * w1 + s2.b * w2;
        float af = s0.a * w0 + s1.a * w1 + s2.a * w2;
        auto* row = pixels + static_cast<std::size_t>(y) * width;
        for (int x = x0; x < x1; ++x, rf += dr_dx, gf += dg_dx, bf += db_dx, af += da_dx) {
            if (af <= 0.5f) continue;
            const std::uint32_t tr = static_cast<std::uint32_t>(std::clamp(rf + 0.5f, 0.0f, 255.0f));
            const std::uint32_t tg = static_cast<std::uint32_t>(std::clamp(gf + 0.5f, 0.0f, 255.0f));
            const std::uint32_t tb = static_cast<std::uint32_t>(std::clamp(bf + 0.5f, 0.0f, 255.0f));
            const std::uint32_t a = af >= 254.5f ? 255u : static_cast<std::uint32_t>(af + 0.5f);
            if (a >= 255u) {
                row[x] = 0xff000000u | (tr << 16) | (tg << 8) | tb;
            } else {
                const std::uint32_t inv_a = 255u - a;
                const std::uint32_t dst = row[x];
                const std::uint32_t r = div255_round(tr * a + ((dst >> 16) & 255u) * inv_a);
                const std::uint32_t g = div255_round(tg * a + ((dst >> 8) & 255u) * inv_a);
                const std::uint32_t b = div255_round(tb * a + (dst & 255u) * inv_a);
                row[x] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}

void raster_alpha_tex_spans(std::uint32_t* pixels, int width, const Rect& rect, const Texture& texture,
                            const Edge& e0, const Edge& e1, const Edge& e2, double reciprocal,
                            const ImVec2& uv0, const ImVec2& uv1, const ImVec2& uv2, ImU32 col) noexcept {
    const std::uint32_t tr = (col >> IM_COL32_R_SHIFT) & 255u;
    const std::uint32_t tg = (col >> IM_COL32_G_SHIFT) & 255u;
    const std::uint32_t tb = (col >> IM_COL32_B_SHIFT) & 255u;
    const std::uint32_t ta = (col >> IM_COL32_A_SHIFT) & 255u;
    if (!ta || texture.width <= 0 || texture.height <= 0) return;
    const double tex_w = static_cast<double>(texture.width);
    const double tex_h = static_cast<double>(texture.height);
    const double u0 = static_cast<double>(uv0.x) * tex_w - 0.5;
    const double u1 = static_cast<double>(uv1.x) * tex_w - 0.5;
    const double u2 = static_cast<double>(uv2.x) * tex_w - 0.5;
    const double v0 = static_cast<double>(uv0.y) * tex_h - 0.5;
    const double v1 = static_cast<double>(uv1.y) * tex_h - 0.5;
    const double v2 = static_cast<double>(uv2.y) * tex_h - 0.5;
    const double du_dx_d = (u0 * e0.x + u1 * e1.x + u2 * e2.x) * reciprocal;
    const double dv_dx_d = (v0 * e0.x + v1 * e1.x + v2 * e2.x) * reciprocal;
    const std::int64_t du_fp = static_cast<std::int64_t>(std::llround(du_dx_d * 65536.0));
    const std::int64_t dv_fp = static_cast<std::int64_t>(std::llround(dv_dx_d * 65536.0));
    const std::int64_t max_u_fp = static_cast<std::int64_t>(texture.width - 1) << 16;
    const std::int64_t max_v_fp = static_cast<std::int64_t>(texture.height - 1) << 16;
    const std::size_t pitch = static_cast<std::size_t>(texture.width) * 4;
    const std::uint32_t opaque_packed = 0xff000000u | (tr << 16) | (tg << 8) | tb;
    const SpanEdge edges[3]{SpanEdge(e0), SpanEdge(e1), SpanEdge(e2)};

    for (int y = rect.top; y < rect.bottom; ++y) {
        const double py = static_cast<double>(y) + 0.5;
        int x0, x1;
        if (!compute_tri_span(rect, edges, py, x0, x1)) continue;
        const double px0 = static_cast<double>(x0) + 0.5;
        const double w0 = e0.at(px0, py) * reciprocal;
        const double w1 = e1.at(px0, py) * reciprocal;
        const double w2 = e2.at(px0, py) * reciprocal;
        std::int64_t u_fp = static_cast<std::int64_t>(std::llround((u0 * w0 + u1 * w1 + u2 * w2) * 65536.0));
        std::int64_t v_fp = static_cast<std::int64_t>(std::llround((v0 * w0 + v1 * w1 + v2 * w2) * 65536.0));
        auto* row = pixels + static_cast<std::size_t>(y) * width;
        if (du_fp == 0 && dv_fp == 0) {
            const std::int64_t uc = std::clamp<std::int64_t>(u_fp, 0, max_u_fp);
            const std::int64_t vc = std::clamp<std::int64_t>(v_fp, 0, max_v_fp);
            const int ix = static_cast<int>(uc >> 16);
            const int iy = static_cast<int>(vc >> 16);
            const unsigned char* row0 = texture.rgba + static_cast<std::size_t>(iy) * pitch + static_cast<std::size_t>(ix) * 4 + 3;
            const std::size_t dx_off = (ix + 1 < texture.width) ? 4 : 0;
            const unsigned char* row1 = row0 + ((iy + 1 < texture.height) ? pitch : 0);
            const std::uint32_t a00 = row0[0], a01 = row0[dx_off];
            const std::uint32_t a10 = row1[0], a11 = row1[dx_off];
            if (!(a00 | a01 | a10 | a11)) continue;
            const std::uint32_t fx = static_cast<std::uint32_t>((uc >> 8) & 255);
            const std::uint32_t fy = static_cast<std::uint32_t>((vc >> 8) & 255);
            const std::uint32_t inv_fx = 256u - fx;
            const std::uint32_t inv_fy = 256u - fy;
            const std::uint32_t sample_a = ((a00 * inv_fx + a01 * fx) * inv_fy + (a10 * inv_fx + a11 * fx) * fy + 32768u) >> 16;
            const std::uint32_t a = (ta == 255u) ? sample_a : div255_round(ta * sample_a);
            if (!a) continue;
            if (a >= 255u) std::fill_n(row + x0, static_cast<std::size_t>(x1 - x0), opaque_packed);
            else blend_solid_span(row, x0, x1, tr * a, tg * a, tb * a, 255u - a);
            continue;
        }
        for (int x = x0; x < x1; ++x, u_fp += du_fp, v_fp += dv_fp) {
            const std::int64_t uc = std::clamp<std::int64_t>(u_fp, 0, max_u_fp);
            const std::int64_t vc = std::clamp<std::int64_t>(v_fp, 0, max_v_fp);
            const int ix = static_cast<int>(uc >> 16);
            const int iy = static_cast<int>(vc >> 16);
            const unsigned char* row0 = texture.rgba + static_cast<std::size_t>(iy) * pitch + static_cast<std::size_t>(ix) * 4 + 3;
            const std::size_t dx_off = (ix + 1 < texture.width) ? 4 : 0;
            const unsigned char* row1 = row0 + ((iy + 1 < texture.height) ? pitch : 0);
            const std::uint32_t a00 = row0[0], a01 = row0[dx_off];
            const std::uint32_t a10 = row1[0], a11 = row1[dx_off];
            if (!(a00 | a01 | a10 | a11)) continue;
            const std::uint32_t fx = static_cast<std::uint32_t>((uc >> 8) & 255);
            const std::uint32_t fy = static_cast<std::uint32_t>((vc >> 8) & 255);
            const std::uint32_t inv_fx = 256u - fx;
            const std::uint32_t inv_fy = 256u - fy;
            const std::uint32_t top_a = a00 * inv_fx + a01 * fx;
            const std::uint32_t bot_a = a10 * inv_fx + a11 * fx;
            const std::uint32_t sample_a = (top_a * inv_fy + bot_a * fy + 32768u) >> 16;
            const std::uint32_t a = (ta == 255u) ? sample_a : div255_round(ta * sample_a);
            if (!a) continue;
            if (a >= 255u) {
                row[x] = opaque_packed;
            } else {
                const std::uint32_t inv_a = 255u - a;
                const std::uint32_t dst = row[x];
                const std::uint32_t r = div255_round(tr * a + ((dst >> 16) & 255u) * inv_a);
                const std::uint32_t g = div255_round(tg * a + ((dst >> 8) & 255u) * inv_a);
                const std::uint32_t b = div255_round(tb * a + (dst & 255u) * inv_a);
                row[x] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}

void raster_triangle(std::uint32_t* pixels, int width, int height, const Rect& clip, const Texture& texture,
                     const ImDrawVert& a, const ImDrawVert& b, const ImDrawVert& c) {
    if (((a.col | b.col | c.col) & 0xff000000u) == 0u) return;
    const double area = Edge(b.pos, c.pos).at(a.pos.x, a.pos.y);
    if (area == 0) return;
    const ImDrawVert& v1 = area > 0 ? b : c;
    const ImDrawVert& v2 = area > 0 ? c : b;
    const Edge e0(v1.pos, v2.pos), e1(v2.pos, a.pos), e2(a.pos, v1.pos);

    const Rect rect{
        (std::max)(clip.left, pixel_bound((std::min)({a.pos.x, b.pos.x, c.pos.x}), width)),
        (std::max)(clip.top, pixel_bound((std::min)({a.pos.y, b.pos.y, c.pos.y}), height)),
        (std::min)(clip.right, pixel_bound((std::max)({a.pos.x, b.pos.x, c.pos.x}), width)),
        (std::min)(clip.bottom, pixel_bound((std::max)({a.pos.y, b.pos.y, c.pos.y}), height))};
    if (rect.left >= rect.right || rect.top >= rect.bottom) return;

    const bool flat_color = a.col == b.col && a.col == c.col;
    const bool flat_uv = a.uv.x == b.uv.x && a.uv.x == c.uv.x && a.uv.y == b.uv.y && a.uv.y == c.uv.y;
    const double reciprocal = 1.0 / std::abs(area);
    if (flat_uv) {
        const Color c0 = vertex_color(a.col);
        bool white_texel = false;
        Color fixed_sample{};
        if (texture.alpha_only && texture.width > 0 && texture.height > 0) {
            const float px = std::clamp(a.uv.x * texture.width - 0.5f, 0.0f, static_cast<float>(texture.width - 1));
            const float py = std::clamp(a.uv.y * texture.height - 0.5f, 0.0f, static_cast<float>(texture.height - 1));
            const int ix = static_cast<int>(px), iy = static_cast<int>(py);
            const std::size_t pitch = static_cast<std::size_t>(texture.width) * 4;
            const unsigned char* r0 = texture.rgba + static_cast<std::size_t>(iy) * pitch + static_cast<std::size_t>(ix) * 4 + 3;
            const std::size_t dx_off = (ix + 1 < texture.width) ? 4 : 0;
            const unsigned char* r1 = r0 + (iy + 1 < texture.height ? pitch : 0);
            if ((r0[0] & r0[dx_off] & r1[0] & r1[dx_off]) == 255u) {
                white_texel = true;
            } else {
                fixed_sample = bilinear(texture, a.uv.x, a.uv.y);
            }
        } else {
            fixed_sample = bilinear(texture, a.uv.x, a.uv.y);
        }
        if (flat_color) {
            raster_flat_spans(pixels, width, rect, e0, e1, e2, white_texel ? c0 : modulate(c0, fixed_sample));
            return;
        }
        const Color c1 = vertex_color(v1.col), c2 = vertex_color(v2.col);
        if (white_texel) {
            raster_shaded_spans(pixels, width, rect, e0, e1, e2, reciprocal, c0, c1, c2);
        } else {
            raster_shaded_spans(pixels, width, rect, e0, e1, e2, reciprocal,
                                modulate(c0, fixed_sample), modulate(c1, fixed_sample), modulate(c2, fixed_sample));
        }
        return;
    }
    if (flat_color && texture.alpha_only) {
        raster_alpha_tex_spans(pixels, width, rect, texture, e0, e1, e2, reciprocal, a.uv, v1.uv, v2.uv, a.col);
        return;
    }

    const Color c0 = vertex_color(a.col), c1 = vertex_color(v1.col), c2 = vertex_color(v2.col);
    raster_pixels(pixels, width, rect, e0, e1, e2, [&](std::uint32_t& dst, double wa, double wb, double wc) {
        const auto w0 = static_cast<float>(wa * reciprocal);
        const auto w1 = static_cast<float>(wb * reciprocal);
        const auto w2 = static_cast<float>(wc * reciprocal);
        const auto interpolate = [w0, w1, w2](float x, float y, float z) { return x * w0 + y * w1 + z * w2; };
        const Color tint = flat_color ? c0 : Color{
            interpolate(c0.r, c1.r, c2.r), interpolate(c0.g, c1.g, c2.g),
            interpolate(c0.b, c1.b, c2.b), interpolate(c0.a, c1.a, c2.a)};
        const Color sample = bilinear(texture,
            interpolate(a.uv.x, v1.uv.x, v2.uv.x), interpolate(a.uv.y, v1.uv.y, v2.uv.y));
        blend(dst, modulate(tint, sample));
    });
}

} // namespace

struct Renderer {
    ImGuiContext* context{};
    Texture avatars;
    std::map<ImTextureData*,Texture> font_textures;
    unsigned texture_creates{},texture_updates{},texture_retires{};
    ImFont *brand_font{}, *header_font{};
    std::vector<unsigned char> avatar_pixels;
    std::vector<std::uint32_t> frame;
    std::array<char, 256> error{};
    std::array<char, 256> font_info{};
    std::array<char,384> font_status{};
    std::array<char,32> hotkey_hint{"Esc / F11"};
    std::array<bool, 256> keys{};
    wuwa_live_embedded_panel::Controller panel;
    ULONGLONG previous_tick{};
    bool ime_visible{};
    bool collapsed{};
    int preferred_height{760};
    int preferred_width{0};
    ImVec2 ime_pos{};
    Action action = Action::none;

    ~Renderer() {
        if (!context) return;
        for(auto& [texture,data]:font_textures){(void)data;texture->SetTexID(ImTextureID_Invalid);texture->BackendUserData=nullptr;texture->SetStatus(ImTextureStatus_Destroyed);}
        for(auto& font_slot:wuwa_live_embedded_theme::preview_fonts)font_slot=nullptr;
        context->IO.BackendPlatformUserData = nullptr;
        ImGui::DestroyContext(context);
    }
};

namespace {

void load_atlas(Renderer& renderer, HMODULE module) {
    const HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(avatar_resource), MAKEINTRESOURCEW(10));
    const HGLOBAL loaded = resource ? LoadResource(module, resource) : nullptr;
    if (!loaded) throw std::runtime_error("Embedded avatar atlas resource 205 is missing");
    renderer.avatar_pixels = wuwa_live_avatars::decode_png(LockResource(loaded), SizeofResource(module, resource));
    if (renderer.avatar_pixels.empty()) throw std::runtime_error("Could not decode embedded avatar atlas resource 205");
    constexpr int edge = static_cast<int>(wuwa_live_avatars::edge);
    renderer.avatars = {renderer.avatar_pixels.data(), edge, edge};
}

void load_fonts(Renderer& renderer, ImGuiIO& io, const wchar_t* directory) {
    std::array<wchar_t, MAX_PATH> system{};
    const auto length = GetWindowsDirectoryW(system.data(), static_cast<UINT>(system.size()));
    const auto font_dir = directory ? std::filesystem::path(directory) :
        (length && length < system.size() ? std::filesystem::path(system.data()) / L"Fonts" : std::filesystem::path{});

    const auto add = [&](const wchar_t* name, float pixels, bool merge = false) -> ImFont* {
        ImFontConfig config;
        config.OversampleH = 2;
        config.OversampleV = 1;
        config.RasterizerDensity = 1.f;
        config.MergeMode = merge;
        if (!name) {
            config.SizePixels = pixels;
            return io.Fonts->AddFontDefault(&config);
        }
        if (font_dir.empty()) return nullptr;
        const auto file = font_dir / name;
        std::error_code error;
        if (!std::filesystem::is_regular_file(file, error)) return nullptr;
        config.FontNo = (wcscmp(name,L"msyh.ttc") == 0 || wcscmp(name,L"msyhbd.ttc") == 0) ? 1u : 0u;
        config.Flags |= ImFontFlags_NoLoadError;
        // Negative reference size selects stb's EM mapping, matching CSS px.
        config.SizePixels = -pixels;
        auto* font = io.Fonts->AddFontFromFileTTF(reinterpret_cast<const char*>(file.u8string().c_str()), 0, &config);
        if (font) {
            font->LegacySize = pixels;
            // FontSrcInit has captured EM scaling. ImGui 1.92.1 clamps using the positive size.
            font->Sources.back()->SizePixels = pixels;
        }
        return font;
    };

    const wchar_t* selected{};
    bool chinese = false;
    constexpr float size = 15.f;
    auto* primary = static_cast<ImFont*>(nullptr);
    for (const auto* name : {L"msyh.ttc", L"msyh.ttf", L"simsun.ttc"}) {
        if ((primary = add(name, size))) { selected = name; chinese = true; break; }
    }
    if (!primary) {
        for (const auto* name : {L"segoeui.ttf", L"arial.ttf", L"tahoma.ttf"}) {
            if ((primary = add(name, size))) { selected = name; break; }
        }
    }
    if (!primary) primary = add(nullptr, size);
    if (!primary) throw std::runtime_error("FONT_DEFAULT_UNAVAILABLE");

    // Each merge belongs to the most recently added size. Glyphs are baked on demand.
    const auto merge_cjk = [&](float pixels) {
        if (chinese) return;
        if (!add(L"meiryo.ttc", pixels, true)) add(L"yugothm.ttc", pixels, true);
        add(L"malgun.ttf", pixels, true);
    };
    merge_cjk(size);
    io.FontDefault = wuwa_live_embedded_theme::preview_fonts[3] = primary;
    for (int pixels = 12; pixels <= 14; ++pixels) {
        const auto point_size = static_cast<float>(pixels);
        auto* face = add(selected, point_size);
        if (!face && selected) face = add(nullptr, point_size);
        if (!face) throw std::runtime_error("FONT_PREVIEW_SIZE_UNAVAILABLE");
        merge_cjk(point_size);
        wuwa_live_embedded_theme::preview_fonts[pixels - 12] = face;
    }
    renderer.header_font = add(selected, 20.f);
    if (renderer.header_font) merge_cjk(20.f);
    else renderer.header_font = primary;
    renderer.brand_font = chinese ? add(L"msyhbd.ttc", size) : nullptr;
    if (!renderer.brand_font) renderer.brand_font = primary;

    float advances[4]{};
    for (int i = 0; i < 4; ++i) {
        const auto* glyph = wuwa_live_embedded_theme::preview_fonts[i]
            ->GetFontBaked(static_cast<float>(i + 12))->FindGlyphNoFallback(0x8868);
        if (glyph) advances[i] = glyph->AdvanceX;
    }
    std::snprintf(renderer.font_info.data(), renderer.font_info.size(),
        "WuWaLive font: %ls; CSS px 12/13/14/15; Han advances %.2f/%.2f/%.2f/%.2f; dynamic glyphs, framebuffer DPI",
        selected ? selected : L"ImGui default", advances[0], advances[1], advances[2], advances[3]);
}

void update_ime(ImGuiContext* context, ImGuiViewport*, ImGuiPlatformImeData* data) {
    auto& renderer = *static_cast<Renderer*>(context->IO.BackendPlatformUserData);
    renderer.ime_visible = data->WantVisible;
    renderer.ime_pos = data->InputPos;
}

const char* paste_from_clipboard(ImGuiContext* context) {
    auto& text = context->ClipboardHandlerData;
    text.clear();
    if (!OpenClipboard(GetForegroundWindow())) return nullptr;
    const HGLOBAL memory = GetClipboardData(CF_UNICODETEXT);
    if (memory) {
        const auto source = static_cast<const wchar_t*>(GlobalLock(memory));
        if (source) {
            const int count = WideCharToMultiByte(CP_UTF8, 0, source, -1, nullptr, 0, nullptr, nullptr);
            if (count > 0) {
                text.resize(count);
                if (!WideCharToMultiByte(CP_UTF8, 0, source, -1, text.Data, count, nullptr, nullptr)) text.clear();
            }
            GlobalUnlock(memory);
        }
    }
    CloseClipboard();
    return text.empty() ? nullptr : text.Data;
}

void copy_to_clipboard(ImGuiContext*, const char* utf8) {
    const HWND owner = GetForegroundWindow();
    const int count = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (!owner || count <= 0 || !OpenClipboard(owner)) return;
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, static_cast<std::size_t>(count) * sizeof(wchar_t));
    if (memory) {
        const auto destination = static_cast<wchar_t*>(GlobalLock(memory));
        int converted{};
        if (destination) {
            converted = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, destination, count);
            GlobalUnlock(memory);
        }
        if (!converted || !EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
    }
    CloseClipboard();
}

void fill_rect_solid(std::uint32_t* pixels, int width, const Rect& q, Color source) noexcept {
    if (source.a <= 0.0f) return;
    const std::size_t count = static_cast<std::size_t>(q.right - q.left);
    if (source.a >= 254.999f) {
        const auto packed = pack_bgra(source.r, source.g, source.b);
        for (int y = q.top; y < q.bottom; ++y)
            std::fill_n(pixels + static_cast<std::size_t>(y) * width + q.left, count, packed);
        return;
    }
    const std::uint32_t a = static_cast<std::uint32_t>(std::clamp(source.a + 0.5f, 0.0f, 255.0f));
    if (!a) return;
    const std::uint32_t inv_a = 255u - a;
    const std::uint32_t sr = static_cast<std::uint32_t>(std::clamp(source.r + 0.5f, 0.0f, 255.0f)) * a;
    const std::uint32_t sg = static_cast<std::uint32_t>(std::clamp(source.g + 0.5f, 0.0f, 255.0f)) * a;
    const std::uint32_t sb = static_cast<std::uint32_t>(std::clamp(source.b + 0.5f, 0.0f, 255.0f)) * a;
    for (int y = q.top; y < q.bottom; ++y) {
        blend_solid_span(pixels + static_cast<std::size_t>(y) * width, q.left, q.right, sr, sg, sb, inv_a);
    }
}

void fill_rect_alpha_glyph(std::uint32_t* pixels, int width, const Rect& q, const Texture& texture,
                           float x0, float y0, float x1, float y1,
                           float u0, float v0, float u1, float v1, ImU32 col) noexcept {
    const std::uint32_t tr = (col >> IM_COL32_R_SHIFT) & 255u;
    const std::uint32_t tg = (col >> IM_COL32_G_SHIFT) & 255u;
    const std::uint32_t tb = (col >> IM_COL32_B_SHIFT) & 255u;
    const std::uint32_t ta = (col >> IM_COL32_A_SHIFT) & 255u;
    if (!ta || texture.width <= 0 || texture.height <= 0) return;
    const double inv_w = 1.0 / static_cast<double>(x1 - x0);
    const double inv_h = 1.0 / static_cast<double>(y1 - y0);
    const double tex_w = static_cast<double>(texture.width);
    const double tex_h = static_cast<double>(texture.height);
    const double du_dx_d = static_cast<double>(u1 - u0) * inv_w * tex_w;
    const double dv_dy_d = static_cast<double>(v1 - v0) * inv_h * tex_h;
    const double u_start_d = (static_cast<double>(u0) + ((static_cast<double>(q.left) + 0.5 - static_cast<double>(x0)) * inv_w) * static_cast<double>(u1 - u0)) * tex_w - 0.5;
    const double v_start_d = (static_cast<double>(v0) + ((static_cast<double>(q.top) + 0.5 - static_cast<double>(y0)) * inv_h) * static_cast<double>(v1 - v0)) * tex_h - 0.5;
    const std::int64_t du_fp = static_cast<std::int64_t>(std::llround(du_dx_d * 65536.0));
    const std::int64_t dv_fp = static_cast<std::int64_t>(std::llround(dv_dy_d * 65536.0));
    const std::int64_t u_start_fp = static_cast<std::int64_t>(std::llround(u_start_d * 65536.0));
    std::int64_t v_fp = static_cast<std::int64_t>(std::llround(v_start_d * 65536.0));
    const std::int64_t max_u_fp = static_cast<std::int64_t>(texture.width - 1) << 16;
    const std::int64_t max_v_fp = static_cast<std::int64_t>(texture.height - 1) << 16;
    const std::size_t pitch = static_cast<std::size_t>(texture.width) * 4;
    const std::uint32_t opaque_packed = 0xff000000u | (tr << 16) | (tg << 8) | tb;

    for (int y = q.top; y < q.bottom; ++y, v_fp += dv_fp) {
        const std::int64_t vc = std::clamp<std::int64_t>(v_fp, 0, max_v_fp);
        const int iy = static_cast<int>(vc >> 16);
        const std::uint32_t fy = static_cast<std::uint32_t>((vc >> 8) & 255);
        const std::uint32_t inv_fy = 256u - fy;
        const unsigned char* row0 = texture.rgba + static_cast<std::size_t>(iy) * pitch;
        const unsigned char* row1 = row0 + (iy + 1 < texture.height ? pitch : 0);
        auto* dst_row = pixels + static_cast<std::size_t>(y) * width;

        std::int64_t u_fp = u_start_fp;
        for (int x = q.left; x < q.right; ++x, u_fp += du_fp) {
            const std::int64_t uc = std::clamp<std::int64_t>(u_fp, 0, max_u_fp);
            const int ix = static_cast<int>(uc >> 16);
            const std::size_t off0 = static_cast<std::size_t>(ix) * 4 + 3;
            const std::size_t off1 = off0 + (ix + 1 < texture.width ? 4 : 0);
            const std::uint32_t a00 = row0[off0], a01 = row0[off1];
            const std::uint32_t a10 = row1[off0], a11 = row1[off1];
            if (!(a00 | a01 | a10 | a11)) continue;
            const std::uint32_t fx = static_cast<std::uint32_t>((uc >> 8) & 255);
            const std::uint32_t inv_fx = 256u - fx;
            const std::uint32_t top_a = a00 * inv_fx + a01 * fx;
            const std::uint32_t bot_a = a10 * inv_fx + a11 * fx;
            const std::uint32_t sample_a = (top_a * inv_fy + bot_a * fy + 32768u) >> 16;
            const std::uint32_t a = (ta == 255u) ? sample_a : div255_round(ta * sample_a);
            if (!a) continue;
            if (a >= 255u) {
                dst_row[x] = opaque_packed;
            } else {
                const std::uint32_t inv_a = 255u - a;
                const std::uint32_t dst = dst_row[x];
                const std::uint32_t r = div255_round(tr * a + ((dst >> 16) & 255u) * inv_a);
                const std::uint32_t g = div255_round(tg * a + ((dst >> 8) & 255u) * inv_a);
                const std::uint32_t b = div255_round(tb * a + (dst & 255u) * inv_a);
                dst_row[x] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}

void rasterize(Renderer& renderer, const ImDrawData& data, int width, int height, std::uint32_t clear_bg = canvas) {
    if(data.Textures)for(auto* source:*data.Textures){
        if(source->Status==ImTextureStatus_WantCreate||source->Status==ImTextureStatus_WantUpdates){
            if(source->Format!=ImTextureFormat_RGBA32)throw std::runtime_error("Private font texture is not RGBA32");
            if(source->Status==ImTextureStatus_WantCreate)++renderer.texture_creates;else ++renderer.texture_updates;
            auto& texture=renderer.font_textures[source];
            texture={static_cast<const unsigned char*>(source->GetPixels()),source->Width,source->Height,true};
            source->SetTexID(texture.id());source->BackendUserData=&texture;source->SetStatus(ImTextureStatus_OK);
        }else if(source->Status==ImTextureStatus_WantDestroy&&source->UnusedFrames>0){
            renderer.font_textures.erase(source);++renderer.texture_retires;
            source->SetTexID(ImTextureID_Invalid);source->BackendUserData=nullptr;source->SetStatus(ImTextureStatus_Destroyed);
        }
    }
    const std::size_t total_pixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    renderer.frame.resize(total_pixels);
    std::fill_n(renderer.frame.data(), total_pixels, clear_bg);
    for (const auto* list : data.CmdLists) {
        for (const auto& command : list->CmdBuffer) {
            if (command.UserCallback) {
                if (command.UserCallback != ImDrawCallback_ResetRenderState) command.UserCallback(list, &command);
                continue;
            }
            if (!command.ElemCount) continue;
            const auto id = command.GetTexID();
            const Texture* texture=id==renderer.avatars.id()?&renderer.avatars:nullptr;

            if(!texture)for(const auto& [source,font]:renderer.font_textures){(void)source;if(id==font.id()){texture=&font;break;}}
            const auto source_clip = command.ClipRect;
            const auto scale=data.FramebufferScale;
            const ImVec4 clip(source_clip.x*scale.x,source_clip.y*scale.y,source_clip.z*scale.x,source_clip.w*scale.y);
            const Rect rect{pixel_bound(clip.x, width), pixel_bound(clip.y, height),
                            pixel_bound(clip.z, width), pixel_bound(clip.w, height)};
            if (rect.left >= rect.right || rect.top >= rect.bottom) continue;
            const auto* vertices = list->VtxBuffer.Data + command.VtxOffset;
            const auto* indices = list->IdxBuffer.Data + command.IdxOffset;
            // The preview uses a capped render size. Keep overlays at native resolution.
            auto& view=renderer.panel.viewport_;
            const auto* stage=renderer.panel.timeline_.get();
            const std::vector<unsigned>* thumbnail=nullptr;
            if(!texture&&id!=view.texture&&(!stage||id!=stage->image.texture)){
                for(auto& card:view.portraits)if(card&&reinterpret_cast<std::uintptr_t>(card.get())==id){
                    thumbnail=&card->pixels;break;
                }
                if(!thumbnail&&stage){
                    for(auto& card:stage->portraitView.portraits)if(card&&reinterpret_cast<std::uintptr_t>(card.get())==id){
                        thumbnail=&card->pixels;break;
                    }
                }
            }
            const bool isStage=stage&&id==stage->image.texture;
            if((isStage||id==view.texture||thumbnail) && command.ElemCount==6){
                if(!isStage&&!thumbnail&&!view.present())continue;
                const auto& source=isStage?stage->image:view;
                const auto& bitmap=thumbnail?*thumbnail:source.pixels;
                const int sourceWidth=thumbnail?wuwa_live_preview::portrait_size:source.width;
                const int sourceHeight=thumbnail?wuwa_live_preview::portrait_size:source.height;
                if(sourceWidth<=0||sourceHeight<=0||bitmap.size()<size_t(sourceWidth)*size_t(sourceHeight))continue;
                const auto pos=vertices[indices[0]].pos;
                const int x=int(std::lround(pos.x*scale.x)),y=int(std::lround(pos.y*scale.y));
                const auto end=vertices[indices[2]].pos;
                const int w=int(std::lround((end.x-pos.x)*scale.x)),h=int(std::lround((end.y-pos.y)*scale.y));
                if(w<=0||h<=0)continue;
                const int left=std::max(x,rect.left),right=std::min(x+w,rect.right);
                const int top=std::max(y,rect.top),bottom=std::min(y+h,rect.bottom);
                if(right>left&&bottom>top){
                    // Fixed-point 16.16 horizontal step + vertical row memcpy reuse during upscaling.
                    const uint64_t stepX=(uint64_t(sourceWidth)<<16)/uint64_t(w);
                    const uint64_t startX=uint64_t(left-x)*stepX;
                    const unsigned maxCol=unsigned(sourceWidth-1);
                    constexpr std::uint32_t stage_bg=0xff11171fu;
                    int prevSrcRow=-1;
                    const std::uint32_t* prevDst=nullptr;
                    const std::size_t rowBytes=static_cast<std::size_t>(right-left)*sizeof(std::uint32_t);
                    for(int row=top;row<bottom;++row){
                        const int srcRow=std::min(sourceHeight-1,(row-y)*sourceHeight/h);
                        auto* dst=renderer.frame.data()+size_t(row)*size_t(width);
                        if(isStage&&srcRow==prevSrcRow&&prevDst){
                            std::memcpy(dst+left,prevDst+left,rowBytes);
                            continue;
                        }
                        const auto* src=bitmap.data()+size_t(srcRow)*size_t(sourceWidth);
                        uint64_t sx=startX;
                        if(isStage){
                            for(int col=left;col<right;++col){
                                const unsigned c=unsigned(sx>>16);
                                const unsigned pixel=src[c<=maxCol?c:maxCol];
                                dst[col]=pixel?pixel:stage_bg;
                                sx+=stepX;
                            }
                            prevSrcRow=srcRow;
                            prevDst=dst;
                        }else{
                            for(int col=left;col<right;++col){
                                const unsigned c=unsigned(sx>>16);
                                const unsigned pixel=src[c<=maxCol?c:maxCol];
                                if(pixel)dst[col]=pixel;
                                sx+=stepX;
                            }
                        }
                    }
                }
                continue;
            }
            if (!texture) throw std::runtime_error("Private draw list used an unknown CPU texture");
            for (unsigned i = 0; i + 2 < command.ElemCount; ) {
                if (i + 5 < command.ElemCount &&
                    indices[i] == indices[i + 3] && indices[i + 2] == indices[i + 4]) {
                    const auto& raw0 = vertices[indices[i]];
                    const auto& raw1 = vertices[indices[i + 1]];
                    const auto& raw2 = vertices[indices[i + 2]];
                    const auto& raw3 = vertices[indices[i + 5]];
                    if (raw0.col == raw1.col && raw0.col == raw2.col && raw0.col == raw3.col &&
                        raw0.pos.y == raw1.pos.y && raw3.pos.y == raw2.pos.y &&
                        raw0.pos.x == raw3.pos.x && raw1.pos.x == raw2.pos.x &&
                        raw0.pos.x < raw1.pos.x && raw0.pos.y < raw3.pos.y) {
                        const float x0 = raw0.pos.x * scale.x, y0 = raw0.pos.y * scale.y;
                        const float x1 = raw2.pos.x * scale.x, y1 = raw2.pos.y * scale.y;
                        const Rect q{
                            (std::max)(rect.left, pixel_bound(x0, width)),
                            (std::max)(rect.top, pixel_bound(y0, height)),
                            (std::min)(rect.right, pixel_bound(x1, width)),
                            (std::min)(rect.bottom, pixel_bound(y1, height))};
                        const bool flat_uv =
                            raw0.uv.x == raw1.uv.x && raw0.uv.x == raw2.uv.x && raw0.uv.x == raw3.uv.x &&
                            raw0.uv.y == raw1.uv.y && raw0.uv.y == raw2.uv.y && raw0.uv.y == raw3.uv.y;
                        if (flat_uv) {
                            if (q.left < q.right && q.top < q.bottom) {
                                const Color source = modulate(vertex_color(raw0.col), bilinear(*texture, raw0.uv.x, raw0.uv.y));
                                fill_rect_solid(renderer.frame.data(), width, q, source);
                            }
                            i += 6;
                            continue;
                        }
                        if (texture->alpha_only &&
                            raw0.uv.y == raw1.uv.y && raw3.uv.y == raw2.uv.y &&
                            raw0.uv.x == raw3.uv.x && raw1.uv.x == raw2.uv.x) {
                            if (q.left < q.right && q.top < q.bottom) {
                                fill_rect_alpha_glyph(renderer.frame.data(), width, q, *texture,
                                    x0, y0, x1, y1, raw0.uv.x, raw0.uv.y, raw2.uv.x, raw2.uv.y, raw0.col);
                            }
                            i += 6;
                            continue;
                        }
                    }
                }
                auto a=vertices[indices[i]],b=vertices[indices[i+1]],c=vertices[indices[i+2]];
                for(auto* vertex:{&a,&b,&c}){vertex->pos.x*=scale.x;vertex->pos.y*=scale.y;}
                raster_triangle(renderer.frame.data(),width,height,rect,*texture,a,b,c);
                i += 3;
            }
        }
    }
}

ImGuiKey map_key(unsigned vk) {
    if (vk >= '0' && vk <= '9') return static_cast<ImGuiKey>(ImGuiKey_0 + vk - '0');
    if (vk >= 'A' && vk <= 'Z') return static_cast<ImGuiKey>(ImGuiKey_A + vk - 'A');
    if (vk >= VK_F1 && vk <= VK_F24) return static_cast<ImGuiKey>(ImGuiKey_F1 + vk - VK_F1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return static_cast<ImGuiKey>(ImGuiKey_Keypad0 + vk - VK_NUMPAD0);
    switch (vk) {
    case VK_TAB: return ImGuiKey_Tab;
    case VK_LEFT: return ImGuiKey_LeftArrow;
    case VK_RIGHT: return ImGuiKey_RightArrow;
    case VK_UP: return ImGuiKey_UpArrow;
    case VK_DOWN: return ImGuiKey_DownArrow;
    case VK_PRIOR: return ImGuiKey_PageUp;
    case VK_NEXT: return ImGuiKey_PageDown;
    case VK_HOME: return ImGuiKey_Home;
    case VK_END: return ImGuiKey_End;
    case VK_INSERT: return ImGuiKey_Insert;
    case VK_DELETE: return ImGuiKey_Delete;
    case VK_BACK: return ImGuiKey_Backspace;
    case VK_SPACE: return ImGuiKey_Space;
    case VK_RETURN: return ImGuiKey_Enter;
    case VK_ESCAPE: return ImGuiKey_Escape;
    case VK_CONTROL: case VK_LCONTROL: return ImGuiKey_LeftCtrl;
    case VK_RCONTROL: return ImGuiKey_RightCtrl;
    case VK_SHIFT: case VK_LSHIFT: return ImGuiKey_LeftShift;
    case VK_RSHIFT: return ImGuiKey_RightShift;
    case VK_MENU: case VK_LMENU: return ImGuiKey_LeftAlt;
    case VK_RMENU: return ImGuiKey_RightAlt;
    case VK_LWIN: return ImGuiKey_LeftSuper;
    case VK_RWIN: return ImGuiKey_RightSuper;
    default: return ImGuiKey_None;
    }
}

} // namespace

Renderer* create(HMODULE module, const wchar_t* profile_root) {
    return create_with_font_directory(module, profile_root, nullptr);
}

__declspec(noinline) Renderer* create_with_font_directory(HMODULE module, const wchar_t* profile_root,
                                                         const wchar_t* font_directory) {
    create_error.fill(0);
    try {
        if (!module) throw std::invalid_argument("Missing module for the private F11 renderer");
        auto renderer = std::make_unique<Renderer>();
        const ContextScope restore(ImGui::GetCurrentContext());
        IMGUI_CHECKVERSION();
        renderer->context = ImGui::CreateContext();
        ImGui::SetCurrentContext(renderer->context);
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.BackendPlatformName = "WuWaLive F11";
        io.BackendPlatformUserData = renderer.get();
        io.BackendRendererName = "WuWaLive CPU BGRA";
        io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset|ImGuiBackendFlags_RendererHasTextures;
        io.Fonts->RendererHasTextures=true;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        ImGui::GetPlatformIO().Platform_SetImeDataFn = update_ime;
        ImGui::GetPlatformIO().Platform_GetClipboardTextFn = paste_from_clipboard;
        ImGui::GetPlatformIO().Platform_SetClipboardTextFn = copy_to_clipboard;
        ImGui::StyleColorsDark();
        auto& style = ImGui::GetStyle();
        style.WindowPadding = ImVec2(0.0f, 0.0f);
        style.WindowBorderSize = 0.0f;
        style.ScrollbarSize = 12.0f;
        style.Colors[ImGuiCol_WindowBg] = ImVec4(21.0f / 255, 27.0f / 255, 36.0f / 255, 1.0f);
        load_fonts(*renderer, io, font_directory);
        load_atlas(*renderer, module);
        auto& view=renderer->panel.viewport_;
        view.texture=reinterpret_cast<std::uintptr_t>(&view);
        for (size_t i = 0; i < wuwa_live_embedded_face::guest_editors.size(); ++i) {
            wuwa_live_embedded_face::guest_editors[i].target(wuwa_live_state::guest_buses[i]);
        }
        if(profile_root && *profile_root){
            wuwa_live_embedded_face::editor.set_directory(profile_root);
            for(auto& e:wuwa_live_embedded_face::guest_editors)e.set_directory(profile_root,false);
            for(auto& e:wuwa_live_embedded_face::cast_editors)e.set_directory(profile_root,false);
        }
        return renderer.release();
    } catch (const std::exception& error) {
        std::snprintf(create_error.data(), create_error.size(), "%s", error.what());
    } catch (...) {
        std::snprintf(create_error.data(), create_error.size(), "Unknown private F11 renderer initialization error");
    }
    return nullptr;
}

void destroy(Renderer* renderer) { delete renderer; }

const char* font_metrics(Renderer* renderer){
    const auto stats=font_texture_stats(renderer);
    std::snprintf(renderer->font_status.data(),renderer->font_status.size(),"%s; live texture bytes=%llu, creates=%u updates=%u retires=%u",renderer->font_info.data(),static_cast<unsigned long long>(stats.bytes),stats.creates,stats.updates,stats.retires);
    return renderer->font_status.data();
}
__declspec(noinline) FontTextureStats font_texture_stats(Renderer* renderer){
    FontTextureStats stats{0,static_cast<unsigned>(renderer->font_textures.size()),renderer->texture_creates,renderer->texture_updates,renderer->texture_retires};
    for(const auto& [source,texture]:renderer->font_textures){(void)texture;stats.bytes+=static_cast<std::uint64_t>(source->Width)*source->Height*4;}
    return stats;
}
void set_hotkey_hint(Renderer* renderer, const char* hint) {
    if (!renderer) return;
    std::snprintf(renderer->hotkey_hint.data(), renderer->hotkey_hint.size(), "%s", (hint && *hint) ? hint : "Esc / F11");
}
bool draw(Renderer* renderer, int width, int height, std::uint32_t language, float pixel_scale, bool hosted) {
    return draw_mode(renderer, width, height, language, pixel_scale, hosted ? DrawMode::hosted : DrawMode::standalone);
}
bool draw_mode(Renderer* renderer, int width, int height, std::uint32_t language, float pixel_scale, DrawMode mode) {
    if (!renderer) return false;
    const bool hosted = (mode == DrawMode::hosted);
    const bool photo = (mode == DrawMode::photo);
    const ContextScope use(renderer->context);
    try {
        if (width <= 0 || height <= 0) throw std::invalid_argument("Invalid private F11 framebuffer size");
        auto& io = ImGui::GetIO();
        io.DisplaySize = ImVec2(width/pixel_scale,height/pixel_scale);
        io.DisplayFramebufferScale=ImVec2(pixel_scale,pixel_scale);
        const auto now = GetTickCount64();
        io.DeltaTime = renderer->previous_tick ? std::clamp(static_cast<float>(now - renderer->previous_tick) / 1000.0f,
                                                            0.001f, 0.1f) : 1.0f / 60.0f;
        renderer->previous_tick = now;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(io.DisplaySize);
        constexpr auto flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        ImGui::PushStyleColor(ImGuiCol_WindowBg, photo ? IM_COL32(16, 19, 25, 255) : IM_COL32(21, 27, 36, 255));
        // The framebuffer clear already paints the entire F11 background.
        const ImGuiWindowFlags background=photo?0:ImGuiWindowFlags_NoBackground;
        if (ImGui::Begin("##WuWaLiveF11Content", nullptr, flags|background)) {
            const auto live_values=wuwa_live_settings::store.get();
            language=live_values.language==1?1u:0u;
            const bool zh = (language == 0);
            if(photo){
                wuwa_live_embedded_theme::ThemeScope theme(true, true);
                auto* dl = ImGui::GetWindowDrawList();
                // Sleek 4-point champagne-gold resonance star in the Photo Mode drawer header.
                const float sx = 20.0f, sy = 21.0f, ro = 7.5f, ri = 2.4f;
                const ImU32 gold = IM_COL32(226, 204, 140, 255);
                dl->AddQuadFilled(ImVec2(sx, sy - ro), ImVec2(sx + ri, sy), ImVec2(sx, sy + ro), ImVec2(sx - ri, sy), gold);
                dl->AddQuadFilled(ImVec2(sx - ro, sy), ImVec2(sx, sy - ri), ImVec2(sx + ro, sy), ImVec2(sx, sy + ri), gold);
                ImGui::SetCursorPos(ImVec2(34, 8));
                ImGui::PushFont(renderer->brand_font);ImGui::AlignTextToFramePadding();
                ImGui::TextColored(ImVec4(240.f/255.f, 242.f/255.f, 246.f/255.f, 1.f), "%s", zh ? "角色演绎" : "WuWaLive");
                ImGui::PopFont();
                ImGui::SameLine();ImGui::SetCursorPosX(io.DisplaySize.x-78);
                ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(0,0,0,0));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(58,51,35,200));
                ImGui::PushFont(renderer->header_font);
                if(ImGui::Button("−###photo_collapse",ImVec2(28,28))){renderer->collapsed=!renderer->collapsed;renderer->action=Action::collapse;}
                ImGui::SameLine(0,8);
                if(ImGui::Button("×###photo_close",ImVec2(28,28)))renderer->action=Action::close;
                ImGui::PopFont();
                ImGui::PopStyleColor(2);
                ImGui::SetCursorPos(ImVec2(0,42));ImGui::Separator();
                if(!renderer->collapsed){
                    constexpr float header = 43.f;
                    constexpr float footer = 30.f;
                    ImGui::SetCursorPos(ImVec2(0,header));
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(14,10));
                    ImGui::PushStyleColor(ImGuiCol_ChildBg,IM_COL32(16,19,25,255));
                    if(ImGui::BeginChild("##photo_body",ImVec2(0,io.DisplaySize.y-header-footer),ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
                        renderer->panel.render_photo_compact(renderer->avatars.id());
                        renderer->preferred_height=static_cast<int>(std::ceil((renderer->panel.preferred_content_height()+header+footer+12)*pixel_scale));
                        renderer->preferred_width=static_cast<int>(std::ceil(renderer->panel.preferred_content_width()));
                    }
                    ImGui::EndChild();ImGui::PopStyleColor();ImGui::PopStyleVar();
                    ImGui::SetCursorPos(ImVec2(0,io.DisplaySize.y-footer));ImGui::Separator();
                    wuwa_live_embedded_theme::FontScope font(12);
                    ImGui::SetCursorPos(ImVec2(14,io.DisplaySize.y-22));
                    ImGui::TextColored(ImVec4(226.f/255.f, 204.f/255.f, 140.f/255.f, 0.85f), "%s", zh ? "视角自由可动" : "Camera stays free");
                    const char* hint = zh ? "拖动顶栏可移动 · 点 × 收起" : "Drag header · Click × to hide";
                    ImGui::SameLine();ImGui::SetCursorPosX(io.DisplaySize.x-14-ImGui::CalcTextSize(hint).x);ImGui::TextDisabled("%s",hint);
                } else {
                    renderer->preferred_height=static_cast<int>(std::ceil(43.f*pixel_scale));
                    renderer->preferred_width=0;
                }
                // Crisp outer champagne-gold hairline matching Photo Mode UI frames.
                dl->AddRect(ImVec2(0.5f, 0.5f), ImVec2(io.DisplaySize.x - 0.5f, io.DisplaySize.y - 0.5f),
                            IM_COL32(226, 204, 140, 96), 8.f, 0, 1.f);
            } else {
                if(!hosted){
                    wuwa_live_embedded_theme::ThemeScope theme(true);
                    ImGui::SetCursorPos(ImVec2(12,8));
                    ImGui::PushFont(renderer->brand_font);ImGui::AlignTextToFramePadding();ImGui::TextUnformatted("WuWaLive");ImGui::PopFont();
                    ImGui::SameLine();ImGui::SetCursorPosX(io.DisplaySize.x-81);
                    ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(0,0,0,0));
                    ImGui::PushFont(renderer->header_font);
                    if(ImGui::Button("−###f11_collapse",ImVec2(30,30))){renderer->collapsed=!renderer->collapsed;renderer->action=Action::collapse;}
                    ImGui::SameLine(0,9);
                    if(ImGui::Button("×###f11_close",ImVec2(30,30)))renderer->action=Action::close;
                    ImGui::PopFont();
                    ImGui::PopStyleColor();
                    ImGui::SetCursorPos(ImVec2(0,46));ImGui::Separator();
                }
                if(!renderer->collapsed){
                    const float header=hosted?0.f:47.f;
                    ImGui::SetCursorPos(ImVec2(0,header));
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(14,12));
                    if(ImGui::BeginChild("##f11_body",ImVec2(0,io.DisplaySize.y-header-35),ImGuiChildFlags_AlwaysUseWindowPadding,ImGuiWindowFlags_NoBackground|ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
                        const auto api=wuwa_live_embedded_ui_adapter::make_ui_api(ImGui::GetContentRegionAvail().x,language,true);
                        renderer->panel.render_content(&api,nullptr,renderer->avatars.id(),wuwa_live_embedded_panel::RenderSurface::reshade);
                        renderer->preferred_height=static_cast<int>(std::ceil((renderer->panel.preferred_content_height()+header+35+12)*pixel_scale));
                        renderer->preferred_width=static_cast<int>(std::ceil(renderer->panel.preferred_content_width()));
                    }
                    ImGui::EndChild();ImGui::PopStyleVar();
                    ImGui::SetCursorPos(ImVec2(0,io.DisplaySize.y-35));ImGui::Separator();
                    wuwa_live_embedded_theme::FontScope font(12);
                    ImGui::SetCursorPos(ImVec2(14,io.DisplaySize.y-26));
                    const auto sign=ImGui::GetCursorScreenPos();float sign_x=sign.x;
                    for(const char c:std::string_view("BEILV123")){const char glyph[]{c,0};ImGui::GetWindowDrawList()->AddText(ImVec2(sign_x,sign.y),IM_COL32(176,195,212,255),glyph);sign_x+=ImGui::CalcTextSize(glyph).x+1.2f;}
                    ImGui::Dummy(ImVec2(sign_x-sign.x,12));
                    const char* hint=hosted?"Esc / F11":(renderer->hotkey_hint[0]?renderer->hotkey_hint.data():"Esc / F11");
                    ImGui::SameLine();ImGui::SetCursorPosX(io.DisplaySize.x-14-ImGui::CalcTextSize(hint).x);ImGui::TextDisabled("%s",hint);
                }else if(!hosted){
                    renderer->preferred_height=static_cast<int>(std::ceil(47.f*pixel_scale));
                    renderer->preferred_width=0;
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::Render();

        rasterize(*renderer, *ImGui::GetDrawData(), width, height, photo ? 0xff101319u : canvas);
        renderer->error.fill(0);
        return true;
    } catch (const std::exception& error) {
        std::snprintf(renderer->error.data(), renderer->error.size(), "%s", error.what());
    } catch (...) {
        std::snprintf(renderer->error.data(), renderer->error.size(), "Unknown private F11 renderer frame error");
    }
    renderer->frame.clear();
    if (renderer->context->WithinFrameScope) {
        auto& io = ImGui::GetIO();
        const bool asserts = io.ConfigErrorRecoveryEnableAssert;
        io.ConfigErrorRecoveryEnableAssert = false;
        ImGui::EndFrame();
        io.ConfigErrorRecoveryEnableAssert = asserts;
    }
    return false;
}

const std::uint32_t* pixels(Renderer* renderer) {
    return renderer && !renderer->frame.empty() ? renderer->frame.data() : nullptr;
}
int preferred_height(Renderer* renderer){return renderer->preferred_height;}
void restore_editor(Renderer* renderer){
    if(renderer->panel.timeline_)renderer->panel.timeline_->layout=1180;
    else renderer->panel.studio_size_=1;
    renderer->preferred_width=static_cast<int>(renderer->panel.preferred_content_width());
}
int preferred_width(Renderer* renderer){return renderer?renderer->preferred_width:0;}

void mouse_move(Renderer* renderer, float x, float y) {
    if (renderer) renderer->context->IO.AddMousePosEvent(x, y);
}

void mouse_button(Renderer* renderer, int button, bool down) {
    if (renderer && button >= 0 && button < ImGuiMouseButton_COUNT) renderer->context->IO.AddMouseButtonEvent(button, down);
}

void mouse_wheel(Renderer* renderer, float vertical) {
    if (renderer) renderer->context->IO.AddMouseWheelEvent(0.0f, vertical);
}

void key(Renderer* renderer, unsigned vk, bool down) {
    if (!renderer || vk >= renderer->keys.size()) return;
    auto& keys = renderer->keys;
    keys[vk] = down;
    auto& io = renderer->context->IO;
    io.AddKeyEvent(ImGuiMod_Ctrl, keys[VK_CONTROL] || keys[VK_LCONTROL] || keys[VK_RCONTROL]);
    io.AddKeyEvent(ImGuiMod_Shift, keys[VK_SHIFT] || keys[VK_LSHIFT] || keys[VK_RSHIFT]);
    io.AddKeyEvent(ImGuiMod_Alt, keys[VK_MENU] || keys[VK_LMENU] || keys[VK_RMENU]);
    io.AddKeyEvent(ImGuiMod_Super, keys[VK_LWIN] || keys[VK_RWIN]);
    const auto mapped = map_key(vk);
    if (mapped != ImGuiKey_None) io.AddKeyEvent(mapped, down);
}

void character(Renderer* renderer, wchar_t code_unit) {
    if (renderer && code_unit >= 0x20 && code_unit != 0x7f) renderer->context->IO.AddInputCharacterUTF16(code_unit);
}

void close_preview(Renderer* renderer){
    if(renderer){
        renderer->panel.close_timeline();
        renderer->panel.close_preview();
        renderer->preferred_width=static_cast<int>(renderer->panel.preferred_content_width());
    }
}
void focus(Renderer* renderer, bool focused) {
    if (!renderer) return;
    auto& io = renderer->context->IO;
    if (!focused) {
        renderer->keys.fill(false);
        io.ClearEventsQueue();
        io.ClearInputKeys();
        io.ClearInputMouse();
        renderer->ime_visible = false;
    }
    io.AddFocusEvent(focused);
}

bool wants_text(Renderer* renderer) { return renderer && renderer->context->IO.WantTextInput; }

bool caret(Renderer* renderer, float& x, float& y) {
    if (!renderer || !renderer->ime_visible) return false;
    x = renderer->ime_pos.x;
    y = renderer->ime_pos.y;
    return true;
}

const char* last_error(Renderer* renderer) {
    return renderer ? renderer->error.data() : create_error.data();
}
Action consume_action(Renderer* renderer) {
    if (!renderer) return Action::none;
    const auto action=renderer->action; renderer->action=Action::none; return action;
}

} // namespace wuwa_live_embedded

namespace wuwa_live_preview {
bool model_supports_tongue(int model) noexcept {
    return stage_model_supports_tongue(model);
}
__declspec(noinline) void run_raster(){
    run_stage_raster();
    auto job=raster_pending.exchange(nullptr);
    if(!job||job.use_count()==1)return;
    auto& frame=job->worker;
    std::shared_ptr<FaceCard> card;
    {
        std::scoped_lock lock(job->mutex);
        if(!job->requested){
            card=std::move(job->portrait);
            if(!card)return;
            job->portraitBusy=true;
        }
        job->requested=false;
        std::copy_n(job->pose.begin(),frame.bone_count,frame.world.begin());
        frame.solo=job->solo;frame.expression=job->expression;frame.tongue=job->tongue;
        frame.width=job->width;frame.height=job->height;frame.scale=job->scale;
        frame.center=job->center;frame.right=job->right;frame.up=job->up;frame.front=job->front;
    }
    frame.dirty=true;
    if(card){
        frame.world=frame.bind;
        frame.solo=0;frame.expression=card->weights;
        frame.width=frame.height=portrait_size;
        frame.scale=portrait_size/17.f;
        frame.center=frame.world[frame.indices[5]].position;
        frame.center.z+=1.6f;
        frame.right={1,0,0};frame.front={0,1,0};frame.up={0,0,1};
        frame.render(true);
        std::scoped_lock lock(job->mutex);
        card->pixels.swap(frame.pixels);
        job->portraitBusy=false;
        first_frame.store(true);
        return;
    }
    frame.render();
    {
        std::scoped_lock lock(job->mutex);
        if(job->requested&&frame.expression!=job->expression)return;
        auto& out=job->finished;
        out.points.swap(frame.points);out.hit.swap(frame.hit);
        std::copy_n(frame.world.begin(),frame.bone_count,out.world.begin());
        out.right=frame.right;out.up=frame.up;out.front=frame.front;out.center=frame.center;
        out.scale=frame.scale;out.solo=frame.solo;out.error=frame.gpuFailed;
        job->ready.swap(frame.pixels);
        job->readyWidth=frame.width;job->readyHeight=frame.height;
    }
    first_frame.store(true);
}
}


