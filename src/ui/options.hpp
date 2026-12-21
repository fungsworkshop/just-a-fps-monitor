#pragma once

#ifdef _WIN32
#include "../config.hpp"
#include "../metrics.hpp"
#include "../small_util.hpp"
#include <windows.h>
#include <cstdint>
#include <optional>
#include <utility>

namespace jfps {

constexpr WORD ID_CHK_FPS            = 1001;
constexpr WORD ID_CHK_CPU_USAGE      = 1002;
constexpr WORD ID_CHK_CPU_TEMP       = 1003;
constexpr WORD ID_CHK_SYS_RAM        = 1004;
constexpr WORD ID_CHK_GPU_USAGE      = 1005;
constexpr WORD ID_CHK_GPU_VRAM       = 1006;
constexpr WORD ID_CHK_GPU_TEMP       = 1007;
constexpr WORD ID_CHK_FPS_1PCT_LOW   = 1008;
constexpr WORD ID_CHK_FRAMETIME      = 1009;

constexpr WORD ID_CHK_OVERLAY_VIS    = 1010;
constexpr WORD ID_CHK_OVERLAY_UNLOCK = 1011;
constexpr WORD ID_CHK_START_MIN      = 1012;
constexpr WORD ID_CHK_RUN_STARTUP    = 1013;

constexpr WORD ID_CMB_MONITOR        = 1019;
constexpr WORD ID_CMB_CORNER         = 1020;
constexpr WORD ID_CMB_REFRESH        = 1021;

constexpr WORD ID_BTN_ZOOM_DEC       = 1022;
constexpr WORD ID_TRK_ZOOM           = 1023;
constexpr WORD ID_BTN_ZOOM_INC       = 1024;
constexpr WORD ID_EDT_ZOOM           = 1025;

constexpr WORD ID_BTN_OPACITY_DEC    = 1026;
constexpr WORD ID_TRK_BG_OPACITY     = 1027;
constexpr WORD ID_BTN_OPACITY_INC    = 1028;
constexpr WORD ID_EDT_BG_OPACITY     = 1029;

constexpr WORD ID_BTN_X_DEC          = 1030;
constexpr WORD ID_EDT_POS_X          = 1031;
constexpr WORD ID_BTN_X_INC          = 1032;
constexpr WORD ID_BTN_Y_DEC          = 1033;
constexpr WORD ID_EDT_POS_Y          = 1034;
constexpr WORD ID_BTN_Y_INC          = 1035;

constexpr WORD ID_LBL_STATUS         = 1040;
constexpr WORD ID_BTN_ENABLE_FPS     = 1041;

constexpr WORD ID_BTN_TRAY           = 1051;
constexpr WORD ID_BTN_EXIT           = 1052;

bool is_syncing_controls();
void select_all_edit_text(HWND hwnd);
bool is_options_visible(HWND hwnd);
DWORD options_window_style();
RECT compute_options_window_rect();
void show_options_window(HWND hwnd);
void hide_options_window(HWND hwnd);

struct OptionsControls {
    static constexpr size_t MAX_MONITOR_ENTRIES = static_cast<size_t>(MONITOR_MAX_INDEX) + 2;

    int32_t dpi            = 96;
    HICON   header_icon    = nullptr;
    HFONT   font_ui        = nullptr;
    HFONT   font_title     = nullptr;
    HFONT   font_section   = nullptr;
    HFONT   font_bold      = nullptr;
    HBRUSH  brush_canvas   = nullptr;
    HBRUSH  brush_card     = nullptr;
    HBRUSH  brush_status   = nullptr;
    HBRUSH  brush_hairline = nullptr;
    HPEN    pen_card       = nullptr;
    HPEN    pen_status     = nullptr;

    HWND chk_fps            = nullptr;
    HWND chk_fps_1pct_low   = nullptr;
    HWND chk_frametime      = nullptr;
    HWND chk_cpu_usage      = nullptr;
    HWND chk_cpu_temp       = nullptr;
    HWND chk_sys_ram        = nullptr;
    HWND chk_gpu_usage      = nullptr;
    HWND chk_gpu_vram       = nullptr;
    HWND chk_gpu_temp       = nullptr;

    HWND chk_overlay_vis    = nullptr;
    HWND cmb_refresh        = nullptr;

    HWND trk_zoom           = nullptr;
    HWND edt_zoom           = nullptr;

    HWND trk_bg_opacity     = nullptr;
    HWND edt_bg_opacity     = nullptr;

    HWND    cmb_monitor        = nullptr;
    int32_t monitor_values[MAX_MONITOR_ENTRIES]{};
    size_t  monitor_count      = 0;
    HWND    chk_overlay_unlock = nullptr;
    HWND    cmb_corner         = nullptr;
    HWND    edt_pos_x          = nullptr;
    HWND    edt_pos_y          = nullptr;

    HWND chk_start_min      = nullptr;
    HWND chk_run_startup    = nullptr;
    HWND lbl_status         = nullptr;
    HWND btn_enable_fps     = nullptr;
    bool showing_enable_btn = false;

    static OptionsControls build(HWND parent, HINSTANCE hinstance, HICON header_icon, const AppConfig& cfg);
    void paint_window(HWND hwnd) const;
    LRESULT ctl_color(HDC hdc, HWND ctrl) const;

    void refresh_monitor_list(int32_t selected_target);
    void sync_from_config(const AppConfig& cfg) const;
    void sync_zoom_controls(uint32_t zoom_pct) const;
    void sync_zoom_text(uint32_t zoom_pct) const;
    uint32_t read_zoom_slider_pct() const;
    std::optional<uint32_t> read_zoom_edit() const;

    void sync_position_fields(int32_t x, int32_t y, AnchorCorner anchor) const;
    std::pair<std::optional<int32_t>, std::optional<int32_t>> read_position_edits() const;

    void sync_bg_opacity_controls(uint8_t pct) const;
    void sync_bg_opacity_text(uint8_t pct) const;
    uint8_t read_bg_opacity_slider() const;
    std::optional<uint8_t> read_bg_opacity_edit() const;

    void read_into_config(AppConfig& cfg) const;

    void update_fps_permission_ui(FpsEngine engine);
    static SmallWStr<256> format_status(const wchar_t* gpu_name, FpsEngine engine, const wchar_t* note);
    void set_status_text(const wchar_t* text) const;
    void destroy_resources();
};

} // namespace jfps
#endif
