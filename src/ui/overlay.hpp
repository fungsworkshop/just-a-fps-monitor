#pragma once

#ifdef _WIN32
#include "../config.hpp"
#include "../metrics.hpp"
#include <windows.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace jfps {

constexpr UINT WM_OVERLAY_MOVED = WM_APP + 105;

class OverlayWindow {
public:
    static std::unique_ptr<OverlayWindow> create(HINSTANCE hinstance, HWND owner_hwnd, const AppConfig& cfg);
    ~OverlayWindow();

    OverlayWindow(const OverlayWindow&) = delete;
    OverlayWindow& operator=(const OverlayWindow&) = delete;

    std::pair<int32_t, int32_t> current_position() const { return {cur_x_, cur_y_}; }
    void apply_config(const AppConfig& cfg);
    void update(const AppConfig& cfg, const MetricsSnapshot& snapshot);

private:
    struct DibSurface {
        HBITMAP   bmp    = nullptr;
        uint32_t* bits   = nullptr;
        int32_t   width  = 0;
        int32_t   height = 0;

        bool create(int32_t w, int32_t h);
        void destroy();
        ~DibSurface() { destroy(); }
    };

    struct RenderKey {
        HudKey       hud;
        uint32_t     zoom_pct       = 100;
        uint8_t      bg_opacity_pct = 75;
        bool         locked         = true;
        AnchorCorner anchor_corner  = AnchorCorner::TopLeft;
        int32_t      overlay_x      = 16;
        int32_t      overlay_y      = 16;
        int32_t      work_left      = 0;
        int32_t      work_top       = 0;
        int32_t      work_right     = 0;
        int32_t      work_bottom    = 0;

        bool operator==(const RenderKey& o) const = default;
    };

    struct BackdropKey {
        int32_t                w              = 0;
        int32_t                h              = 0;
        uint8_t                bg_opacity_pct = 75;
        bool                   locked         = true;
        uint32_t               zoom_pct       = 100;
        std::optional<int32_t> divider_y;

        bool operator==(const BackdropKey& o) const = default;
    };

    OverlayWindow() = default;
    void release_surfaces();
    bool ensure_mem_dc();
    void ensure_fonts(int32_t font_px, int32_t fps_font_px);
    bool ensure_surfaces(int32_t w, int32_t h);
    std::pair<int32_t, int32_t> compute_position(const AppConfig& cfg, int32_t w, int32_t h, const RECT& work) const;

    HWND                      hwnd_         = nullptr;
    DWORD                     own_pid_      = 0;
    HDC                       mem_dc_       = nullptr;
    HFONT                     font_mono_    = nullptr;
    HFONT                     font_label_   = nullptr;
    HFONT                     font_fps_     = nullptr;
    int32_t                   font_px_      = 0;
    int32_t                   ascent_label_ = 0;
    int32_t                   ascent_mono_  = 0;
    int32_t                   ascent_fps_   = 0;
    int32_t                   cur_x_        = 16;
    int32_t                   cur_y_        = 16;
    DibSurface                out_dib_;
    DibSurface                mask_dib_;
    std::vector<uint32_t>     backdrop_cache_;
    std::optional<BackdropKey> backdrop_key_;
    std::optional<RenderKey>   last_key_;
    std::optional<RECT>        last_active_work_;
    bool                      visible_      = false;
};

} // namespace jfps
#endif
