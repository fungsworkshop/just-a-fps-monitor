#include "config.hpp"

#include <algorithm>

#ifdef _WIN32
#include "win_util.hpp"
#include <windows.h>
#endif

namespace jfps {

SmallStr<16> format_zoom_value(uint32_t zoom_pct) {
    const uint32_t tenths = (zoom_pct + 5u) / 10u;
    const uint32_t whole  = tenths / 10u;
    const uint32_t frac   = tenths % 10u;
    char buf[16];
    size_t pos = 0;
    char digits[12];
    size_t nd = 0;
    uint32_t w = whole;
    do {
        digits[nd++] = static_cast<char>('0' + (w % 10u));
        w /= 10u;
    } while (w > 0);
    while (nd > 0) buf[pos++] = digits[--nd];
    buf[pos++] = '.';
    buf[pos++] = static_cast<char>('0' + frac);
    buf[pos]   = '\0';
    return SmallStr<16>(buf);
}

std::optional<uint32_t> parse_zoom_input(std::string_view raw) {
    auto is_space = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    };
    while (!raw.empty() && is_space(raw.front())) raw.remove_prefix(1);
    while (!raw.empty() && is_space(raw.back())) raw.remove_suffix(1);
    while (!raw.empty() && (raw.back() == 'x' || raw.back() == 'X')) raw.remove_suffix(1);
    while (!raw.empty() && is_space(raw.back())) raw.remove_suffix(1);
    if (raw.empty() || raw.size() > 32) {
        return std::nullopt;
    }

    size_t i = 0;
    if (raw[i] == '+') {
        ++i;
        if (i >= raw.size()) return std::nullopt;
    }

    uint64_t whole = 0;
    uint64_t frac  = 0;
    uint64_t frac_scale = 1;
    bool seen_digit = false;
    bool seen_dot   = false;

    for (; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c >= '0' && c <= '9') {
            seen_digit = true;
            const uint32_t d = static_cast<uint32_t>(c - '0');
            if (!seen_dot) {
                if (whole < 1000000ULL) whole = whole * 10ULL + d;
            } else if (frac_scale < 100000ULL) {
                frac = frac * 10ULL + d;
                frac_scale *= 10ULL;
            }
        } else if (c == '.' && !seen_dot) {
            seen_dot = true;
        } else {
            return std::nullopt;
        }
    }
    if (!seen_digit || (whole == 0 && frac == 0)) {
        return std::nullopt;
    }

    // Convert whole + frac/frac_scale into rounded percentage (x100).
    const uint64_t frac_pct = (frac * 100ULL + frac_scale / 2ULL) / frac_scale;
    const uint64_t total_pct = whole * 100ULL + frac_pct;
    const uint32_t raw_pct = (total_pct >= static_cast<uint64_t>(ZOOM_MAX_PCT))
        ? ZOOM_MAX_PCT
        : static_cast<uint32_t>(total_pct);
    const uint32_t clamped = std::clamp(raw_pct, ZOOM_MIN_PCT, ZOOM_MAX_PCT);
    return ((clamped + ZOOM_STEP_PCT / 2) / ZOOM_STEP_PCT) * ZOOM_STEP_PCT;
}

void AppConfig::sanitize() {
    if (refresh_ms <= 374) {
        refresh_ms = 250;
    } else if (refresh_ms <= 749) {
        refresh_ms = 500;
    } else if (refresh_ms <= 1499) {
        refresh_ms = 1000;
    } else {
        refresh_ms = 2000;
    }
    uint32_t clamped_zoom = std::clamp(zoom_pct, ZOOM_MIN_PCT, ZOOM_MAX_PCT);
    zoom_pct = ((clamped_zoom + ZOOM_STEP_PCT / 2) / ZOOM_STEP_PCT) * ZOOM_STEP_PCT;
    bg_opacity_pct = std::min<uint8_t>(bg_opacity_pct, 100);
    monitor_target = std::clamp<int32_t>(monitor_target, MONITOR_ACTIVE_GAME, MONITOR_MAX_INDEX);
    overlay_x = std::clamp<int32_t>(overlay_x, -16000, 16000);
    overlay_y = std::clamp<int32_t>(overlay_y, -16000, 16000);
}

bool AppConfig::any_fps_metric_enabled() const {
    return show_fps || show_fps_1pct_low || show_frametime;
}

bool AppConfig::any_metric_enabled() const {
    return any_fps_metric_enabled() || show_cpu_usage || show_cpu_temp || show_sys_ram ||
           show_gpu_usage || show_gpu_vram || show_gpu_temp;
}

#ifdef _WIN32

namespace {

constexpr const wchar_t* REG_SUBKEY      = L"Software\\JustAFpsMonitor";
constexpr const wchar_t* REG_RUN_KEY     = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* REG_RUN_VALUE   = L"JustAFpsMonitor";

uint32_t reg_read_u32(HKEY hkey, const wchar_t* name, uint32_t fallback) {
    DWORD val = 0;
    DWORD cb = sizeof(val);
    DWORD type = 0;
    if (RegQueryValueExW(hkey, name, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &cb) == ERROR_SUCCESS &&
        type == REG_DWORD) {
        return val;
    }
    return fallback;
}

bool reg_read_bool(HKEY hkey, const wchar_t* name, bool fallback) {
    return reg_read_u32(hkey, name, fallback ? 1u : 0u) != 0;
}

void reg_write_u32(HKEY hkey, const wchar_t* name, uint32_t val) {
    DWORD dw = val;
    RegSetValueExW(hkey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&dw), sizeof(dw));
}

bool read_startup_registered() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, KEY_READ, &hkey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD cb = 0;
    bool exists = RegQueryValueExW(hkey, REG_RUN_VALUE, nullptr, &type, nullptr, &cb) == ERROR_SUCCESS;
    RegCloseKey(hkey);
    return exists;
}

void sync_startup_key(bool enable) {
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr) !=
        ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        auto exe = current_exe_wide();
        if (!exe.empty()) {
            SmallWStr<1100> cmd(L"\"");
            cmd.append(exe.c_str(), exe.size());
            cmd.append(L"\" --minimized");
            RegSetValueExW(
                hkey,
                REG_RUN_VALUE,
                0,
                REG_SZ,
                reinterpret_cast<const BYTE*>(cmd.c_str()),
                static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(hkey, REG_RUN_VALUE);
    }
    RegCloseKey(hkey);
}

} // namespace

AppConfig AppConfig::load() {
    AppConfig cfg;
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_SUBKEY, 0, KEY_READ, &hkey) == ERROR_SUCCESS) {
        cfg.show_fps          = reg_read_bool(hkey, L"ShowFps", cfg.show_fps);
        cfg.show_fps_1pct_low = reg_read_bool(hkey, L"ShowFps1PctLow", cfg.show_fps_1pct_low);
        cfg.show_frametime    = reg_read_bool(hkey, L"ShowFrameTime", cfg.show_frametime);
        cfg.show_cpu_usage    = reg_read_bool(hkey, L"ShowCpuUsage", cfg.show_cpu_usage);
        cfg.show_cpu_temp     = reg_read_bool(hkey, L"ShowCpuTemp", cfg.show_cpu_temp);
        cfg.show_sys_ram      = reg_read_bool(hkey, L"ShowSysRam", cfg.show_sys_ram);
        cfg.show_gpu_usage    = reg_read_bool(hkey, L"ShowGpuUsage", cfg.show_gpu_usage);
        cfg.show_gpu_vram     = reg_read_bool(hkey, L"ShowGpuVram", cfg.show_gpu_vram);
        cfg.show_gpu_temp     = reg_read_bool(hkey, L"ShowGpuTemp", cfg.show_gpu_temp);

        cfg.overlay_visible = reg_read_bool(hkey, L"OverlayVisible", cfg.overlay_visible);
        cfg.overlay_locked  = reg_read_bool(hkey, L"OverlayLocked", cfg.overlay_locked);
        cfg.monitor_target  = static_cast<int32_t>(reg_read_u32(hkey, L"MonitorTarget", static_cast<uint32_t>(cfg.monitor_target)));
        cfg.anchor_corner   = anchor_from_u32(reg_read_u32(hkey, L"AnchorCorner", static_cast<uint32_t>(cfg.anchor_corner)));
        cfg.overlay_x       = static_cast<int32_t>(reg_read_u32(hkey, L"OverlayX", static_cast<uint32_t>(cfg.overlay_x)));
        cfg.overlay_y       = static_cast<int32_t>(reg_read_u32(hkey, L"OverlayY", static_cast<uint32_t>(cfg.overlay_y)));
        cfg.refresh_ms      = reg_read_u32(hkey, L"RefreshMs", cfg.refresh_ms);
        cfg.zoom_pct        = reg_read_u32(hkey, L"ZoomPct", cfg.zoom_pct);
        cfg.bg_opacity_pct  = static_cast<uint8_t>(std::min<uint32_t>(reg_read_u32(hkey, L"BgOpacityPct", cfg.bg_opacity_pct), 100u));

        cfg.start_minimized = reg_read_bool(hkey, L"StartMinimized", cfg.start_minimized);
        cfg.run_at_startup  = reg_read_bool(hkey, L"RunAtStartup", read_startup_registered());
        RegCloseKey(hkey);
    } else {
        cfg.run_at_startup = read_startup_registered();
    }
    cfg.sanitize();
    return cfg;
}

bool AppConfig::save() const {
    AppConfig clean = *this;
    clean.sanitize();

    HKEY hkey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_SUBKEY, 0, nullptr, 0, KEY_WRITE, nullptr, &hkey, nullptr) !=
        ERROR_SUCCESS) {
        return false;
    }

    reg_write_u32(hkey, L"ShowFps", clean.show_fps ? 1 : 0);
    reg_write_u32(hkey, L"ShowFps1PctLow", clean.show_fps_1pct_low ? 1 : 0);
    reg_write_u32(hkey, L"ShowFrameTime", clean.show_frametime ? 1 : 0);
    reg_write_u32(hkey, L"ShowCpuUsage", clean.show_cpu_usage ? 1 : 0);
    reg_write_u32(hkey, L"ShowCpuTemp", clean.show_cpu_temp ? 1 : 0);
    reg_write_u32(hkey, L"ShowSysRam", clean.show_sys_ram ? 1 : 0);
    reg_write_u32(hkey, L"ShowGpuUsage", clean.show_gpu_usage ? 1 : 0);
    reg_write_u32(hkey, L"ShowGpuVram", clean.show_gpu_vram ? 1 : 0);
    reg_write_u32(hkey, L"ShowGpuTemp", clean.show_gpu_temp ? 1 : 0);

    reg_write_u32(hkey, L"OverlayVisible", clean.overlay_visible ? 1 : 0);
    reg_write_u32(hkey, L"OverlayLocked", clean.overlay_locked ? 1 : 0);
    reg_write_u32(hkey, L"MonitorTarget", static_cast<uint32_t>(clean.monitor_target));
    reg_write_u32(hkey, L"AnchorCorner", static_cast<uint32_t>(clean.anchor_corner));
    reg_write_u32(hkey, L"OverlayX", static_cast<uint32_t>(clean.overlay_x));
    reg_write_u32(hkey, L"OverlayY", static_cast<uint32_t>(clean.overlay_y));
    reg_write_u32(hkey, L"RefreshMs", clean.refresh_ms);
    reg_write_u32(hkey, L"ZoomPct", clean.zoom_pct);
    reg_write_u32(hkey, L"BgOpacityPct", clean.bg_opacity_pct);

    reg_write_u32(hkey, L"StartMinimized", clean.start_minimized ? 1 : 0);
    reg_write_u32(hkey, L"RunAtStartup", clean.run_at_startup ? 1 : 0);

    RegCloseKey(hkey);
    if (read_startup_registered() != clean.run_at_startup) {
        sync_startup_key(clean.run_at_startup);
    }
    return true;
}

#else

AppConfig AppConfig::load() { return AppConfig{}; }
bool AppConfig::save() const { return true; }

#endif

} // namespace jfps
