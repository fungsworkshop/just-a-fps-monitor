#pragma once

#include "small_util.hpp"
#include <cstdint>
#include <optional>
#include <string_view>

namespace jfps {

enum class AnchorCorner : uint32_t {
    TopLeft = 0,
    TopRight = 1,
    BottomLeft = 2,
    BottomRight = 3,
    Custom = 4,
};

inline AnchorCorner anchor_from_u32(uint32_t v) {
    switch (v) {
        case 0: return AnchorCorner::TopLeft;
        case 1: return AnchorCorner::TopRight;
        case 2: return AnchorCorner::BottomLeft;
        case 3: return AnchorCorner::BottomRight;
        default: return AnchorCorner::Custom;
    }
}

inline const wchar_t* anchor_label(AnchorCorner c) {
    switch (c) {
        case AnchorCorner::TopLeft:     return L"Top-Left";
        case AnchorCorner::TopRight:    return L"Top-Right";
        case AnchorCorner::BottomLeft:  return L"Bottom-Left";
        case AnchorCorner::BottomRight: return L"Bottom-Right";
        case AnchorCorner::Custom:      return L"Custom (X, Y)";
    }
    return L"Custom (X, Y)";
}

constexpr uint32_t ZOOM_MIN_PCT    = 100; // 1.0x
constexpr uint32_t ZOOM_MAX_PCT    = 400; // 4.0x
constexpr uint32_t ZOOM_STEP_PCT   = 10;  // 0.1x
constexpr uint8_t  BG_OPACITY_STEP = 5;   // 5%

/// Monitor anchoring target stored in AppConfig::monitor_target:
/// -1 = Follow active game monitor, 0 = Primary monitor, 1..16 = Display 1..N.
constexpr int32_t MONITOR_ACTIVE_GAME = -1;
constexpr int32_t MONITOR_PRIMARY     = 0;
constexpr int32_t MONITOR_MAX_INDEX   = 16;

/// Format zoom percentage as an editable 0.1x string (e.g. 100 -> "1.0", 150 -> "1.5").
SmallStr<16> format_zoom_value(uint32_t zoom_pct);

/// Parse user-entered zoom text (e.g. "1.5", "1.5x", "2") into a snapped 100..=400 percentage.
std::optional<uint32_t> parse_zoom_input(std::string_view raw);

/// Persistent user settings saved to Windows Registry (`HKCU\Software\JustAFpsMonitor`).
struct AppConfig {
    bool show_fps          = true;
    bool show_fps_1pct_low = false;
    bool show_frametime    = false;
    bool show_cpu_usage    = true;
    bool show_cpu_temp     = true;
    bool show_sys_ram      = true;
    bool show_gpu_usage    = true;
    bool show_gpu_vram     = true;
    bool show_gpu_temp     = true;

    bool         overlay_visible = true;
    bool         overlay_locked  = true;
    int32_t      monitor_target  = MONITOR_PRIMARY;
    AnchorCorner anchor_corner   = AnchorCorner::TopLeft;
    int32_t      overlay_x       = 16;
    int32_t      overlay_y       = 16;
    uint32_t     refresh_ms      = 500;
    uint32_t     zoom_pct        = 100;
    uint8_t      bg_opacity_pct  = 75;

    bool start_minimized = false;
    bool run_at_startup  = false;

    void sanitize();
    bool any_fps_metric_enabled() const;
    bool any_metric_enabled() const;

    static AppConfig load();
    bool save() const;
};

} // namespace jfps
