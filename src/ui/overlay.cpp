#include "overlay.hpp"

#ifdef _WIN32
#include "../win_util.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>

namespace jfps {
namespace {

constexpr const wchar_t* OVERLAY_CLASS = L"JustAFpsMonitorOverlayClass";
constexpr uint32_t BASE_FONT_PX        = 14;
constexpr int32_t  MARGIN_PX           = 16;

HWND g_overlay_owner  = nullptr;
bool g_overlay_locked = true;

HFONT create_mono_font(int32_t px_size) {
    return CreateFontW(
        -px_size, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_MODERN, L"Consolas");
}

HFONT create_label_font(int32_t px_size) {
    return CreateFontW(
        -px_size, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

LRESULT CALLBACK overlay_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_NCHITTEST:
            return g_overlay_locked ? HTCLIENT : HTCAPTION;
        case WM_EXITSIZEMOVE: {
            RECT rc{};
            if (GetWindowRect(hwnd, &rc) && g_overlay_owner) {
                PostMessageW(
                    g_overlay_owner,
                    WM_OVERLAY_MOVED,
                    static_cast<WPARAM>(static_cast<intptr_t>(rc.left)),
                    static_cast<LPARAM>(rc.top));
            }
            return 0;
        }
        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

/// Convert UTF-8 (ASCII + °) to UTF-16 on the stack to avoid per-run heap allocations.
template <typename Fn>
auto with_wide_text(std::string_view text, Fn&& fn) {
    wchar_t stack_buf[64];
    int len = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), stack_buf, 64);
    if (len > 0) {
        return fn(stack_buf, len);
    }
    int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    HeapBuf<wchar_t> heap;
    if (needed > 0 && heap.resize(static_cast<size_t>(needed))) {
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), heap.data(), needed);
        return fn(heap.data(), needed);
    }
    return fn(L"", 0);
}

inline uint32_t blend_over(uint32_t dst, Rgb col, uint32_t src_a) {
    if (src_a == 0) return dst;
    const uint32_t da  = (dst >> 24) & 0xFFu;
    const uint32_t dr  = (dst >> 16) & 0xFFu;
    const uint32_t dg  = (dst >> 8) & 0xFFu;
    const uint32_t db  = dst & 0xFFu;
    const uint32_t inv = 255u - src_a;
    const uint32_t pr  = std::min<uint32_t>(255u, (static_cast<uint32_t>(col.r) * src_a + dr * inv + 127u) / 255u);
    const uint32_t pg  = std::min<uint32_t>(255u, (static_cast<uint32_t>(col.g) * src_a + dg * inv + 127u) / 255u);
    const uint32_t pb  = std::min<uint32_t>(255u, (static_cast<uint32_t>(col.b) * src_a + db * inv + 127u) / 255u);
    const uint32_t pa  = std::min<uint32_t>(255u, src_a + (da * inv + 127u) / 255u);
    return (pa << 24) | (pr << 16) | (pg << 8) | pb;
}

inline float rounded_rect_sdf(float px, float py, float w, float h, float r) {
    const float hx = w * 0.5f - r;
    const float hy = h * 0.5f - r;
    const float qx = std::fabs(px - w * 0.5f) - hx;
    const float qy = std::fabs(py - h * 0.5f) - hy;
    const float ox = std::max(qx, 0.0f);
    const float oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

struct ScaledLayout {
    int32_t font_px;
    int32_t fps_font_px;
    int32_t pad_x;
    int32_t pad_y;
    int32_t line_h;
    int32_t fps_row_h;
    int32_t divider_gap;
    int32_t label_gap;
    float   radius;
    float   border_px;
    int32_t shadow_off;

    static ScaledLayout from_zoom(uint32_t zoom_pct) {
        const float z = static_cast<float>(std::clamp(zoom_pct, 100u, 400u)) / 100.0f;
        ScaledLayout s{};
        s.font_px     = static_cast<int32_t>(std::max(10.0f, std::round(static_cast<float>(BASE_FONT_PX) * z)));
        s.fps_font_px = s.font_px * 2;
        s.pad_x       = static_cast<int32_t>(std::max(8.0f, std::round(13.0f * z)));
        s.pad_y       = static_cast<int32_t>(std::max(5.0f, std::round(9.0f * z)));
        s.line_h      = s.font_px + static_cast<int32_t>(std::max(4.0f, std::round(6.0f * z)));
        s.fps_row_h   = s.fps_font_px + static_cast<int32_t>(std::max(2.0f, std::round(2.0f * z)));
        s.divider_gap = static_cast<int32_t>(std::max(5.0f, std::round(9.0f * z)));
        s.label_gap   = static_cast<int32_t>(std::max(6.0f, std::round(10.0f * z)));
        s.radius      = std::clamp(9.0f * z, 6.0f, 22.0f);
        s.border_px   = std::clamp(1.0f * z, 1.0f, 2.5f);
        s.shadow_off  = static_cast<int32_t>(std::clamp(std::round(z), 1.0f, 3.0f));
        return s;
    }
};

enum class FontKind { ValueMono, LabelSans, FpsLarge };

struct DrawRun {
    std::string_view text;
    int32_t          x = 0;
    int32_t          y = 0;
    int32_t          w = 0;
    int32_t          h = 0;
    Rgb              color;
    FontKind         font = FontKind::ValueMono;
};

SIZE measure_text(HDC dc, HFONT font, std::string_view text) {
    HGDIOBJ old = SelectObject(dc, font);
    SIZE sz{0, 0};
    with_wide_text(text, [&](const wchar_t* ptr, int len) {
        GetTextExtentPoint32W(dc, ptr, len, &sz);
        return 0;
    });
    SelectObject(dc, old);
    return sz;
}

int32_t font_ascent(HDC dc, HFONT font) {
    HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    return tm.tmAscent;
}

void fill_rounded_backdrop(
    uint32_t* pixels,
    int32_t w,
    int32_t h,
    const ScaledLayout& sc,
    uint8_t bg_opacity_pct,
    bool locked,
    std::optional<int32_t> divider_y)
{
    const uint32_t base_bg_a = (static_cast<uint32_t>(std::min<uint8_t>(bg_opacity_pct, 100)) * 255u + 50u) / 100u;
    const uint32_t eff_bg_a  = locked ? base_bg_a : std::max<uint32_t>(base_bg_a, 48u);

    if (eff_bg_a == 0 && locked) {
        std::memset(pixels, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint32_t));
        return;
    }

    const Rgb bg_rgb{13, 16, 23};
    Rgb border_rgb{0, 0, 0};
    uint32_t border_a = 0;
    if (!locked) {
        border_rgb = {102, 255, 136};
        border_a   = 225u;
    } else if (base_bg_a > 0) {
        border_rgb = {62, 74, 92};
        border_a   = std::max<uint32_t>(32u, (base_bg_a * 225u) / 255u);
    }

    const float wf = static_cast<float>(w);
    const float hf = static_cast<float>(h);
    const float r  = sc.radius;
    const float bw = sc.border_px;

    for (int32_t y = 0; y < h; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int32_t x = 0; x < w; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float d  = rounded_rect_sdf(px, py, wf, hf, r);
            if (d >= 0.5f) {
                pixels[row + static_cast<size_t>(x)] = 0;
                continue;
            }
            const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
            const bool on_border = (border_a > 0 && d > -bw);
            const Rgb col = on_border ? border_rgb : bg_rgb;
            const float af = static_cast<float>(on_border ? border_a : eff_bg_a) * cov;
            const uint32_t a = std::min<uint32_t>(255u, static_cast<uint32_t>(std::lround(af)));
            const uint32_t pr = (static_cast<uint32_t>(col.r) * a + 127u) / 255u;
            const uint32_t pg = (static_cast<uint32_t>(col.g) * a + 127u) / 255u;
            const uint32_t pb = (static_cast<uint32_t>(col.b) * a + 127u) / 255u;
            pixels[row + static_cast<size_t>(x)] = (a << 24) | (pr << 16) | (pg << 8) | pb;
        }
    }

    if (divider_y.has_value() && base_bg_a > 20 && *divider_y > 2 && *divider_y < h - 2) {
        const int32_t div_h = static_cast<int32_t>(std::max(1.0f, std::round(sc.border_px)));
        const uint32_t div_a = std::clamp<uint32_t>((base_bg_a * 96u) / 255u, 20u, 96u);
        const Rgb div_rgb{110, 128, 152};
        const int32_t y_end = std::min(h - 1, *divider_y + div_h);
        const int32_t x_end = std::max(sc.pad_x, w - sc.pad_x);
        for (int32_t yy = *divider_y; yy < y_end; ++yy) {
            const size_t row = static_cast<size_t>(yy) * static_cast<size_t>(w);
            for (int32_t xx = sc.pad_x; xx < x_end; ++xx) {
                pixels[row + static_cast<size_t>(xx)] =
                    blend_over(pixels[row + static_cast<size_t>(xx)], div_rgb, div_a);
            }
        }
    }
}

void composite_runs(
    HDC mem_dc,
    HFONT font_mono,
    HFONT font_label,
    HFONT font_fps,
    uint32_t* out,
    HBITMAP mask_bmp,
    uint32_t* mask,
    int32_t w,
    int32_t h,
    const DrawRun* runs,
    size_t run_count,
    const ScaledLayout& sc,
    uint8_t bg_opacity_pct)
{
    std::memset(mask, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint32_t));
    HGDIOBJ old_bmp = SelectObject(mem_dc, mask_bmp);
    SetBkMode(mem_dc, TRANSPARENT);
    SetTextColor(mem_dc, RGB(255, 255, 255));

    int32_t min_x = w, max_x = 0, min_y = h, max_y = 0;

    for (size_t i = 0; i < run_count; ++i) {
        const auto& run = runs[i];
        min_x = std::min(min_x, std::max(0, run.x));
        max_x = std::max(max_x, std::min(w, run.x + run.w));
        min_y = std::min(min_y, std::max(0, run.y));
        max_y = std::max(max_y, std::min(h, run.y + run.h));

        HFONT font = (run.font == FontKind::ValueMono) ? font_mono
                   : (run.font == FontKind::LabelSans) ? font_label
                                                       : font_fps;
        HGDIOBJ old_font = SelectObject(mem_dc, font);
        with_wide_text(run.text, [&](const wchar_t* ptr, int len) {
            TextOutW(mem_dc, run.x, run.y, ptr, len);
            return 0;
        });
        SelectObject(mem_dc, old_font);
    }
    SelectObject(mem_dc, old_bmp);

    const uint32_t shadow_strength = (bg_opacity_pct < 40) ? 220u : (bg_opacity_pct < 75) ? 150u : 95u;
    const int32_t sh = sc.shadow_off;
    const Rgb black{0, 0, 0};

    // Pass 1: Drop shadow restricted to tight text bounding box
    const int32_t sy0 = std::clamp(min_y + sh, sh, h);
    const int32_t sy1 = std::clamp(max_y + sh, sy0, h);
    const int32_t sx0 = std::clamp(min_x + sh, sh, w);
    const int32_t sx1 = std::clamp(max_x + sh, sx0, w);

    for (int32_t py = sy0; py < sy1; ++py) {
        const size_t dst_row = static_cast<size_t>(py) * static_cast<size_t>(w);
        const size_t src_row = static_cast<size_t>(py - sh) * static_cast<size_t>(w);
        for (int32_t px = sx0; px < sx1; ++px) {
            const uint32_t cov = mask[src_row + static_cast<size_t>(px - sh)] & 0xFFu;
            if (cov == 0) continue;
            const uint32_t sa = (cov * shadow_strength + 127u) / 255u;
            out[dst_row + static_cast<size_t>(px)] = blend_over(out[dst_row + static_cast<size_t>(px)], black, sa);
        }
    }

    // Pass 2: 100% opaque colored anti-aliased text runs
    for (size_t i = 0; i < run_count; ++i) {
        const auto& run = runs[i];
        const int32_t x0 = std::max(0, run.x);
        const int32_t x1 = std::min(w, run.x + run.w);
        const int32_t y0 = std::max(0, run.y);
        const int32_t y1 = std::min(h, run.y + run.h);
        for (int32_t py = y0; py < y1; ++py) {
            const size_t row = static_cast<size_t>(py) * static_cast<size_t>(w);
            for (int32_t px = x0; px < x1; ++px) {
                const uint32_t cov = mask[row + static_cast<size_t>(px)] & 0xFFu;
                if (cov == 0) continue;
                out[row + static_cast<size_t>(px)] = blend_over(out[row + static_cast<size_t>(px)], run.color, cov);
            }
        }
    }
}

} // namespace

bool OverlayWindow::DibSurface::create(int32_t w, int32_t h) {
    destroy();
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* raw = nullptr;
    HBITMAP hbmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &raw, nullptr, 0);
    if (!hbmp || !raw) return false;

    bmp    = hbmp;
    bits   = static_cast<uint32_t*>(raw);
    width  = w;
    height = h;
    return true;
}

void OverlayWindow::DibSurface::destroy() {
    if (bmp) {
        DeleteObject(bmp);
        bmp = nullptr;
    }
    bits = nullptr;
    width = 0;
    height = 0;
}

HeapBox<OverlayWindow> OverlayWindow::create(HINSTANCE hinstance, HWND owner_hwnd, const AppConfig& cfg) {
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = overlay_wnd_proc;
    wc.hInstance     = hinstance;
    wc.lpszClassName = OVERLAY_CLASS;
    RegisterClassExW(&wc);

    DWORD ex_style = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    if (cfg.overlay_locked) ex_style |= WS_EX_TRANSPARENT;

    HWND hwnd = CreateWindowExW(
        ex_style, OVERLAY_CLASS, L"Just a FPS monitor HUD", WS_POPUP,
        cfg.overlay_x, cfg.overlay_y, 200, 120,
        nullptr, nullptr, hinstance, nullptr);
    if (!hwnd) return nullptr;

    g_overlay_owner  = owner_hwnd;
    g_overlay_locked = cfg.overlay_locked;

    auto win = HeapBox<OverlayWindow>::make();
    if (!win) {
        DestroyWindow(hwnd);
        return nullptr;
    }
    win->hwnd_    = hwnd;
    win->own_pid_ = GetCurrentProcessId();
    win->cur_x_   = cfg.overlay_x;
    win->cur_y_   = cfg.overlay_y;

    const auto sc = ScaledLayout::from_zoom(cfg.zoom_pct);
    win->ensure_fonts(sc.font_px, sc.fps_font_px);
    win->apply_config(cfg);
    return win;
}

OverlayWindow::~OverlayWindow() {
    release_surfaces();
    if (hwnd_) DestroyWindow(hwnd_);
    if (font_mono_)  DeleteObject(font_mono_);
    if (font_label_) DeleteObject(font_label_);
    if (font_fps_)   DeleteObject(font_fps_);
}

void OverlayWindow::release_surfaces() {
    if (mem_dc_) {
        DeleteDC(mem_dc_);
        mem_dc_ = nullptr;
    }
    out_dib_.destroy();
    mask_dib_.destroy();
    backdrop_cache_.reset();
    backdrop_key_.reset();
    last_key_.reset();
}

bool OverlayWindow::ensure_mem_dc() {
    if (!mem_dc_) {
        mem_dc_ = CreateCompatibleDC(nullptr);
    }
    return mem_dc_ != nullptr;
}

void OverlayWindow::ensure_fonts(int32_t font_px, int32_t fps_font_px) {
    if (font_px == font_px_ && font_mono_ && font_label_ && font_fps_) return;
    if (font_mono_)  DeleteObject(font_mono_);
    if (font_label_) DeleteObject(font_label_);
    if (font_fps_)   DeleteObject(font_fps_);
    font_mono_  = create_mono_font(font_px);
    font_label_ = create_label_font(font_px);
    font_fps_   = create_mono_font(fps_font_px);
    font_px_    = font_px;
    if (ensure_mem_dc()) {
        ascent_label_ = font_ascent(mem_dc_, font_label_);
        ascent_mono_  = font_ascent(mem_dc_, font_mono_);
        ascent_fps_   = font_ascent(mem_dc_, font_fps_);
    }
    backdrop_key_.reset();
    last_key_.reset();
}

bool OverlayWindow::ensure_surfaces(int32_t w, int32_t h) {
    if (!out_dib_.bmp || !mask_dib_.bmp || out_dib_.width != w || out_dib_.height != h) {
        if (!out_dib_.create(w, h) || !mask_dib_.create(w, h)) return false;
        backdrop_key_.reset();
    }
    return true;
}

void OverlayWindow::apply_config(const AppConfig& cfg) {
    LONG_PTR cur_ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    LONG_PTR want_ex = cfg.overlay_locked
        ? (cur_ex | WS_EX_TRANSPARENT)
        : (cur_ex & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT));
    if (want_ex != cur_ex) {
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, want_ex);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    g_overlay_locked = cfg.overlay_locked;

    const auto sc = ScaledLayout::from_zoom(cfg.zoom_pct);
    ensure_fonts(sc.font_px, sc.fps_font_px);
    last_key_.reset();

    if ((!cfg.overlay_visible || !cfg.any_metric_enabled()) && visible_) {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
        release_surfaces();
    }
}

std::pair<int32_t, int32_t> OverlayWindow::compute_position(
    const AppConfig& cfg,
    int32_t w,
    int32_t h,
    const RECT& work) const
{
    if (cfg.anchor_corner == AnchorCorner::Custom) {
        return {cfg.overlay_x, cfg.overlay_y};
    }

    switch (cfg.anchor_corner) {
        case AnchorCorner::TopLeft:     return {work.left + MARGIN_PX, work.top + MARGIN_PX};
        case AnchorCorner::TopRight:    return {work.right - w - MARGIN_PX, work.top + MARGIN_PX};
        case AnchorCorner::BottomLeft:  return {work.left + MARGIN_PX, work.bottom - h - MARGIN_PX};
        case AnchorCorner::BottomRight: return {work.right - w - MARGIN_PX, work.bottom - h - MARGIN_PX};
        case AnchorCorner::Custom:      return {cfg.overlay_x, cfg.overlay_y};
    }
    return {cfg.overlay_x, cfg.overlay_y};
}

void OverlayWindow::update(const AppConfig& cfg, const MetricsSnapshot& snapshot) {
    if (!cfg.overlay_visible || !cfg.any_metric_enabled()) {
        if (visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
            release_surfaces();
        }
        return;
    }

    RECT work{};
    if (cfg.anchor_corner != AnchorCorner::Custom) {
        work = resolve_monitor_work_area(cfg.monitor_target, own_pid_, last_active_work_);
    }

    const RenderKey new_key{
        HudKey::from_snapshot(cfg, snapshot),
        cfg.zoom_pct,
        cfg.bg_opacity_pct,
        cfg.overlay_locked,
        cfg.anchor_corner,
        cfg.overlay_x,
        cfg.overlay_y,
        static_cast<int32_t>(work.left),
        static_cast<int32_t>(work.top),
        static_cast<int32_t>(work.right),
        static_cast<int32_t>(work.bottom),
    };

    if (visible_ && last_key_.has_value() && *last_key_ == new_key) {
        return;
    }

    if (!ensure_mem_dc()) return;

    const OverlayLayout hud = build_overlay_layout(cfg, new_key.hud);
    const auto sc = ScaledLayout::from_zoom(cfg.zoom_pct);
    ensure_fonts(sc.font_px, sc.fps_font_px);

    constexpr size_t MAX_RUNS = 20;
    DrawRun runs[MAX_RUNS];
    size_t  run_count  = 0;
    auto push_run = [&](DrawRun r) {
        if (run_count < MAX_RUNS) runs[run_count++] = r;
    };

    int32_t y          = sc.pad_y;
    int32_t max_right  = sc.pad_x + 40;
    int32_t max_bottom = sc.pad_y;
    std::optional<int32_t> divider_y;

    // 1. Hero 2x FPS header (baseline-aligned between 2x Consolas number and Segoe UI "FPS")
    if (hud.fps.has_value()) {
        const SIZE num_sz = measure_text(mem_dc_, font_fps_, hud.fps->value.view());
        const SIZE tag_sz = measure_text(mem_dc_, font_label_, "FPS");
        const int32_t tag_gap = (sc.label_gap * 3) / 5;
        const int32_t tag_y   = y + (ascent_fps_ - ascent_label_);

        push_run({hud.fps->value.view(), sc.pad_x, y, num_sz.cx, num_sz.cy, hud.fps->value_color, FontKind::FpsLarge});
        push_run({"FPS", sc.pad_x + num_sz.cx + tag_gap, tag_y, tag_sz.cx, tag_sz.cy, hud.fps->tag_color, FontKind::LabelSans});

        max_right  = std::max<int32_t>(max_right, sc.pad_x + num_sz.cx + tag_gap + tag_sz.cx);
        max_bottom = std::max<int32_t>({max_bottom, y + num_sz.cy, tag_y + tag_sz.cy});
        y += std::max<int32_t>(num_sz.cy, sc.fps_row_h);
    }

    // 1b. Secondary FPS telemetry sub-row (1% Low FPS and/or Frame Time ms)
    if (hud.fps_sub_count > 0) {
        const char* sub_tpl = (cfg.show_fps_1pct_low && cfg.show_frametime)
            ? "1% 888  88.8 ms"
            : (cfg.show_fps_1pct_low ? "1% 888" : "88.8 ms");
        max_right = std::max<int32_t>(max_right, sc.pad_x + measure_text(mem_dc_, font_mono_, sub_tpl).cx);

        int32_t cx = sc.pad_x;
        for (size_t i = 0; i < hud.fps_sub_count; ++i) {
            const auto& span = hud.fps_sub[i];
            const SIZE s_sz = measure_text(mem_dc_, font_mono_, span.text.view());
            push_run({span.text.view(), cx, y, s_sz.cx, s_sz.cy, span.color, FontKind::ValueMono});
            max_bottom = std::max<int32_t>(max_bottom, y + s_sz.cy);
            cx += s_sz.cx;
        }
        max_right = std::max(max_right, cx);
        y += sc.line_h - (sc.line_h - sc.font_px) / 2;
    }

    if ((hud.fps.has_value() || hud.fps_sub_count > 0) && hud.row_count > 0) {
        divider_y = y + sc.divider_gap / 2;
        y += sc.divider_gap;
    }

    // 2. Tidy column-aligned hardware rows (baseline-aligned Segoe UI labels & Consolas values)
    if (hud.row_count > 0) {
        const int32_t lbl_col_w   = measure_text(mem_dc_, font_label_, "VRAM").cx;
        const int32_t val_start_x = sc.pad_x + lbl_col_w + sc.label_gap;
        const int32_t row_ascent  = std::max(ascent_label_, ascent_mono_);
        const int32_t lbl_off_y   = row_ascent - ascent_label_;
        const int32_t val_off_y   = row_ascent - ascent_mono_;

        if (cfg.show_gpu_vram || cfg.show_sys_ram) {
            const bool need_3digit =
                (cfg.show_sys_ram && new_key.hud.ram_total >= 100) ||
                (cfg.show_gpu_vram && new_key.hud.vram_total.has_value() && *new_key.hud.vram_total >= 100);
            const char* tpl = need_3digit ? "888 / 888 GB" : "88 / 88 GB";
            const int32_t min_val_w = measure_text(mem_dc_, font_mono_, tpl).cx;
            max_right = std::max(max_right, val_start_x + min_val_w);
        }

        for (size_t r = 0; r < hud.row_count; ++r) {
            const auto& row = hud.rows[r];
            const SIZE lbl_sz = measure_text(mem_dc_, font_label_, row.label);
            const int32_t lbl_y = y + lbl_off_y;
            push_run({row.label, sc.pad_x, lbl_y, lbl_sz.cx, lbl_sz.cy, row.label_color, FontKind::LabelSans});
            max_bottom = std::max<int32_t>(max_bottom, lbl_y + lbl_sz.cy);

            int32_t cx = val_start_x;
            const int32_t val_y = y + val_off_y;
            for (size_t s = 0; s < row.span_count; ++s) {
                const auto& span = row.spans[s];
                const SIZE s_sz = measure_text(mem_dc_, font_mono_, span.text.view());
                push_run({span.text.view(), cx, val_y, s_sz.cx, s_sz.cy, span.color, FontKind::ValueMono});
                max_bottom = std::max<int32_t>(max_bottom, val_y + s_sz.cy);
                cx += s_sz.cx;
            }
            max_right = std::max(max_right, cx);
            y += sc.line_h;
        }
        y -= (sc.line_h - sc.font_px) / 2;
    }

    const int32_t w = std::clamp(max_right + sc.pad_x + sc.shadow_off + 2, 64, 3400);
    const int32_t h = std::clamp(std::max(y, max_bottom) + sc.pad_y + sc.shadow_off, 36, 2200);
    const auto [x, y_pos] = compute_position(cfg, w, h, work);

    if (ensure_surfaces(w, h)) {
        const BackdropKey bd_key{w, h, cfg.bg_opacity_pct, cfg.overlay_locked, cfg.zoom_pct, divider_y};
        if (!backdrop_key_.has_value() || *backdrop_key_ != bd_key) {
            if (!backdrop_cache_.resize(static_cast<size_t>(w) * static_cast<size_t>(h))) return;
            fill_rounded_backdrop(backdrop_cache_.data(), w, h, sc, cfg.bg_opacity_pct, cfg.overlay_locked, divider_y);
            backdrop_key_ = bd_key;
        }

        std::memcpy(out_dib_.bits, backdrop_cache_.data(), backdrop_cache_.size() * sizeof(uint32_t));
        composite_runs(
            mem_dc_, font_mono_, font_label_, font_fps_,
            out_dib_.bits, mask_dib_.bmp, mask_dib_.bits,
            w, h, runs, run_count, sc, cfg.bg_opacity_pct);

        cur_x_ = x;
        cur_y_ = y_pos;

        HGDIOBJ old_bmp = SelectObject(mem_dc_, out_dib_.bmp);
        POINT pt_dst{x, y_pos};
        POINT pt_src{0, 0};
        SIZE sz{w, h};
        BLENDFUNCTION blend{};
        blend.BlendOp             = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat         = AC_SRC_ALPHA;

        UpdateLayeredWindow(hwnd_, nullptr, &pt_dst, &sz, mem_dc_, &pt_src, 0, &blend, ULW_ALPHA);
        SelectObject(mem_dc_, old_bmp);

        if (!visible_) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            visible_ = true;
        }
        last_key_ = new_key;
    }
}

} // namespace jfps
#endif
