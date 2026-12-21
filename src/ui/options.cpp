#include "options.hpp"

#ifdef _WIN32
#include "../version.hpp"
#include "../win_util.hpp"
#include <commctrl.h>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cwchar>

namespace jfps {
namespace {

constexpr uint32_t REFRESH_OPTIONS[4] = {250, 500, 1000, 2000};

constexpr COLORREF COL_CANVAS        = RGB(243, 245, 248);
constexpr COLORREF COL_CARD          = RGB(255, 255, 255);
constexpr COLORREF COL_CARD_BORDER   = RGB(220, 226, 234);
constexpr COLORREF COL_STATUS_BG     = RGB(238, 242, 247);
constexpr COLORREF COL_STATUS_BORDER = RGB(210, 218, 228);
constexpr COLORREF COL_TEXT_PRIMARY  = RGB( 24,  31,  42);
constexpr COLORREF COL_TEXT_MUTED    = RGB(100, 114, 132);
constexpr COLORREF COL_HAIRLINE      = RGB(224, 229, 236);

std::atomic<bool> g_syncing{false};

int32_t query_system_dpi() {
    using FnGetDpiForSystem = UINT (WINAPI*)();
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
        auto fn = reinterpret_cast<FnGetDpiForSystem>(
            reinterpret_cast<uintptr_t>(GetProcAddress(u32, "GetDpiForSystem")));
        if (fn) {
            UINT d = fn();
            if (d >= 96) return static_cast<int32_t>(d);
        }
    }
    HDC hdc = GetDC(nullptr);
    int32_t dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    return std::max<int32_t>(96, dpi);
}

SmallStr<256> read_edit_utf8(HWND hwnd) {
    wchar_t buf[64]{};
    int len = GetWindowTextW(hwnd, buf, 64);
    if (len <= 0) return {};
    return wide_to_utf8(std::wstring_view(buf, static_cast<size_t>(std::min(len, 63))));
}

#ifndef BCM_SETSHIELD
#define BCM_SETSHIELD 0x160C
#endif

void set_text_i32(HWND hwnd, int32_t value) {
    wchar_t buf[24];
    wsprintfW(buf, L"%d", value);
    SetWindowTextW(hwnd, buf);
}

void set_text_zoom(HWND hwnd, uint32_t zoom_pct) {
    const uint32_t tenths = (zoom_pct + 5u) / 10u;
    wchar_t buf[16];
    wsprintfW(buf, L"%u.%u", tenths / 10u, tenths % 10u);
    SetWindowTextW(hwnd, buf);
}

HFONT make_segoe_font(int32_t px, int weight) {
    return CreateFontW(
        -px, 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

} // namespace

bool is_syncing_controls() {
    return g_syncing.load(std::memory_order_relaxed);
}

void select_all_edit_text(HWND hwnd) {
    SendMessageW(hwnd, EM_SETSEL, 0, -1);
}

bool is_options_visible(HWND hwnd) {
    return IsWindowVisible(hwnd) != 0;
}

DWORD options_window_style() {
    return WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
}

RECT compute_options_window_rect() {
    const int32_t dpi = query_system_dpi();
    const int32_t client_w = (468 * dpi) / 96;
    const int32_t client_h = (656 * dpi) / 96;
    RECT rc{0, 0, client_w, client_h};
    AdjustWindowRectEx(&rc, options_window_style(), FALSE, 0);
    const int32_t w = rc.right - rc.left;
    const int32_t h = rc.bottom - rc.top;

    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int32_t work_w = work.right - work.left;
    const int32_t work_h = work.bottom - work.top;
    const int32_t x = work.left + std::max<int32_t>(8, (work_w - w) / 2);
    const int32_t y = work.top  + std::max<int32_t>(8, (work_h - h) / 2);
    return RECT{x, y, x + w, y + h};
}

void show_options_window(HWND hwnd) {
    ShowWindow(hwnd, SW_SHOW);
    ShowWindow(hwnd, SW_RESTORE);
    SetForegroundWindow(hwnd);
}

void hide_options_window(HWND hwnd) {
    ShowWindow(hwnd, SW_HIDE);
}

OptionsControls OptionsControls::build(
    HWND parent,
    HINSTANCE hinstance,
    HICON header_icon,
    const AppConfig& cfg)
{
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC  = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    OptionsControls c;
    c.dpi            = query_system_dpi();
    c.header_icon    = header_icon;
    auto s = [&](int32_t v) { return (v * c.dpi) / 96; };

    c.font_ui        = make_segoe_font(s(13), FW_NORMAL);
    c.font_title     = make_segoe_font(s(17), FW_SEMIBOLD);
    c.font_section   = make_segoe_font(s(11), FW_BOLD);
    c.font_bold      = make_segoe_font(s(13), FW_SEMIBOLD);

    c.brush_canvas   = CreateSolidBrush(COL_CANVAS);
    c.brush_card     = CreateSolidBrush(COL_CARD);
    c.brush_status   = CreateSolidBrush(COL_STATUS_BG);
    c.brush_hairline = CreateSolidBrush(COL_HAIRLINE);
    c.pen_card       = CreatePen(PS_SOLID, 1, COL_CARD_BORDER);
    c.pen_status     = CreatePen(PS_SOLID, 1, COL_STATUS_BORDER);

    auto make_ctrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                         int32_t x, int32_t y, int32_t w, int32_t h, WORD id, HFONT font) -> HWND {
        HWND hctrl = CreateWindowExW(
            0, cls, text, WS_CHILD | WS_VISIBLE | style,
            s(x), s(y), s(w), s(h),
            parent, reinterpret_cast<HMENU>(static_cast<uintptr_t>(id)), hinstance, nullptr);
        if (hctrl && font) {
            SendMessageW(hctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        }
        return hctrl;
    };

    auto make_chk = [&](const wchar_t* text, int32_t x, int32_t y, int32_t w, WORD id) -> HWND {
        return make_ctrl(L"BUTTON", text, BS_AUTOCHECKBOX | WS_TABSTOP, x, y, w, 20, id, c.font_ui);
    };

    // Card 1: Monitored Metrics (y=44..188)
    c.chk_fps          = make_chk(L"Real-Time Game FPS",   32,  70, 196, ID_CHK_FPS);
    c.chk_fps_1pct_low = make_chk(L"1% Low FPS",           32,  92, 196, ID_CHK_FPS_1PCT_LOW);
    c.chk_frametime    = make_chk(L"Frame Time (ms)",      32, 114, 196, ID_CHK_FRAMETIME);
    c.chk_cpu_usage    = make_chk(L"CPU Usage (%)",        32, 136, 196, ID_CHK_CPU_USAGE);
    c.chk_cpu_temp     = make_chk(L"CPU Temp (\u00B0C)",   32, 158, 196, ID_CHK_CPU_TEMP);

    c.chk_gpu_usage    = make_chk(L"GPU Usage (%)",       246,  70, 190, ID_CHK_GPU_USAGE);
    c.chk_gpu_vram     = make_chk(L"GPU VRAM (GB / GB)",  246,  92, 190, ID_CHK_GPU_VRAM);
    c.chk_gpu_temp     = make_chk(L"GPU Temp (\u00B0C)",  246, 114, 190, ID_CHK_GPU_TEMP);
    c.chk_sys_ram      = make_chk(L"System RAM (GB / GB)",246, 136, 190, ID_CHK_SYS_RAM);

    // Card 2: Overlay & Appearance (y=196..328)
    c.chk_overlay_vis = make_chk(L"Show Overlay (Ctrl+Shift+O)", 32, 224, 204, ID_CHK_OVERLAY_VIS);

    make_ctrl(L"STATIC", L"Refresh", 0, 246, 227, 52, 20, 0, c.font_ui);
    c.cmb_refresh = make_ctrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL,
                              302, 223, 134, 140, ID_CMB_REFRESH, c.font_ui);

    // Zoom row
    make_ctrl(L"STATIC", L"Zoom", 0, 32, 261, 70, 20, 0, c.font_ui);
    make_ctrl(L"BUTTON", L"-", BS_PUSHBUTTON | WS_TABSTOP, 106, 257, 26, 24, ID_BTN_ZOOM_DEC, c.font_bold);
    c.trk_zoom = make_ctrl(L"msctls_trackbar32", L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP,
                           136, 255, 200, 28, ID_TRK_ZOOM, c.font_ui);
    SendMessageW(c.trk_zoom, TBM_SETRANGEMIN, FALSE, ZOOM_MIN_PCT / 10);
    SendMessageW(c.trk_zoom, TBM_SETRANGEMAX, TRUE,  ZOOM_MAX_PCT / 10);
    SendMessageW(c.trk_zoom, TBM_SETTICFREQ,  5, 0);
    make_ctrl(L"BUTTON", L"+", BS_PUSHBUTTON | WS_TABSTOP, 340, 257, 26, 24, ID_BTN_ZOOM_INC, c.font_bold);
    c.edt_zoom = make_ctrl(L"EDIT", L"1.0", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_CENTER,
                           372, 258, 44, 22, ID_EDT_ZOOM, c.font_ui);
    make_ctrl(L"STATIC", L"x", 0, 420, 261, 16, 20, 0, c.font_ui);

    // BG Opacity row (aligned identically with Zoom)
    make_ctrl(L"STATIC", L"BG Opacity", 0, 32, 295, 70, 20, 0, c.font_ui);
    make_ctrl(L"BUTTON", L"-", BS_PUSHBUTTON | WS_TABSTOP, 106, 291, 26, 24, ID_BTN_OPACITY_DEC, c.font_bold);
    c.trk_bg_opacity = make_ctrl(L"msctls_trackbar32", L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP,
                                 136, 289, 200, 28, ID_TRK_BG_OPACITY, c.font_ui);
    SendMessageW(c.trk_bg_opacity, TBM_SETRANGEMIN, FALSE, 0);
    SendMessageW(c.trk_bg_opacity, TBM_SETRANGEMAX, TRUE,  100);
    SendMessageW(c.trk_bg_opacity, TBM_SETTICFREQ,  10, 0);
    make_ctrl(L"BUTTON", L"+", BS_PUSHBUTTON | WS_TABSTOP, 340, 291, 26, 24, ID_BTN_OPACITY_INC, c.font_bold);
    c.edt_bg_opacity = make_ctrl(L"EDIT", L"75", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_CENTER,
                                 372, 292, 44, 22, ID_EDT_BG_OPACITY, c.font_ui);
    make_ctrl(L"STATIC", L"%", 0, 420, 295, 16, 20, 0, c.font_ui);

    // Card 3: Position (y=336..464)
    make_ctrl(L"STATIC", L"Monitor", 0, 32, 365, 58, 20, 0, c.font_ui);
    c.cmb_monitor = make_ctrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL,
                              96, 361, 340, 180, ID_CMB_MONITOR, c.font_ui);

    c.chk_overlay_unlock = make_chk(L"Unlock Position (Drag)", 32, 398, 196, ID_CHK_OVERLAY_UNLOCK);

    make_ctrl(L"STATIC", L"Anchor", 0, 246, 401, 52, 20, 0, c.font_ui);
    c.cmb_corner = make_ctrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL,
                             302, 397, 134, 140, ID_CMB_CORNER, c.font_ui);

    make_ctrl(L"STATIC", L"Pos X", 0, 32, 434, 46, 20, 0, c.font_ui);
    make_ctrl(L"BUTTON", L"-20", BS_PUSHBUTTON | WS_TABSTOP,  84, 430, 38, 24, ID_BTN_X_DEC, c.font_ui);
    c.edt_pos_x = make_ctrl(L"EDIT", L"16", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_CENTER,
                            126, 431, 50, 22, ID_EDT_POS_X, c.font_ui);
    make_ctrl(L"BUTTON", L"+20", BS_PUSHBUTTON | WS_TABSTOP, 180, 430, 38, 24, ID_BTN_X_INC, c.font_ui);

    make_ctrl(L"STATIC", L"Pos Y", 0, 246, 434, 46, 20, 0, c.font_ui);
    make_ctrl(L"BUTTON", L"-20", BS_PUSHBUTTON | WS_TABSTOP, 302, 430, 38, 24, ID_BTN_Y_DEC, c.font_ui);
    c.edt_pos_y = make_ctrl(L"EDIT", L"16", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_CENTER,
                            344, 431, 50, 22, ID_EDT_POS_Y, c.font_ui);
    make_ctrl(L"BUTTON", L"+20", BS_PUSHBUTTON | WS_TABSTOP, 398, 430, 38, 24, ID_BTN_Y_INC, c.font_ui);

    // Card 4: System & Status (y=472..598)
    c.chk_start_min   = make_chk(L"Start Minimized to Tray",  32, 498, 198, ID_CHK_START_MIN);
    c.chk_run_startup = make_chk(L"Run at Windows Startup",  246, 498, 190, ID_CHK_RUN_STARTUP);

    c.lbl_status = make_ctrl(L"STATIC", L"Initializing sensors...", SS_NOPREFIX,
                             40, 530, 388, 52, ID_LBL_STATUS, c.font_ui);
    c.btn_enable_fps = make_ctrl(L"BUTTON", L"Enable Game FPS",
                                 BS_PUSHBUTTON | WS_TABSTOP, 300, 542, 130, 28, ID_BTN_ENABLE_FPS, c.font_ui);
    if (c.btn_enable_fps) {
        SendMessageW(c.btn_enable_fps, BCM_SETSHIELD, 0, TRUE);
        ShowWindow(c.btn_enable_fps, SW_HIDE);
    }

    const AnchorCorner corners[5] = {
        AnchorCorner::TopLeft, AnchorCorner::TopRight, AnchorCorner::BottomLeft,
        AnchorCorner::BottomRight, AnchorCorner::Custom,
    };
    for (AnchorCorner corner : corners) {
        SendMessageW(c.cmb_corner, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(anchor_label(corner)));
    }
    for (uint32_t ms : REFRESH_OPTIONS) {
        wchar_t label[32];
        wsprintfW(label, L"%u ms", ms);
        SendMessageW(c.cmb_refresh, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    }

    // Bottom Action Bar (y=614..644)
    make_ctrl(L"BUTTON", L"Minimize to Tray", BS_PUSHBUTTON | WS_TABSTOP,  18, 614, 208, 30, ID_BTN_TRAY, c.font_bold);
    make_ctrl(L"BUTTON", L"Exit",             BS_PUSHBUTTON | WS_TABSTOP, 242, 614, 208, 30, ID_BTN_EXIT, c.font_ui);

    c.refresh_monitor_list(cfg.monitor_target);
    c.sync_from_config(cfg);
    return c;
}

void OptionsControls::paint_window(HWND hwnd) const {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);
    if (!hdc) return;

    auto s = [&](int32_t v) { return (v * dpi) / 96; };

    FillRect(hdc, &ps.rcPaint, brush_canvas);

    if (header_icon) {
        DrawIconEx(hdc, s(18), s(8), header_icon, s(28), s(28), 0, nullptr, DI_NORMAL);
    }

    SetBkMode(hdc, TRANSPARENT);

    HGDIOBJ old_font = SelectObject(hdc, font_title);
    SetTextColor(hdc, COL_TEXT_PRIMARY);
    TextOutW(hdc, s(54), s(13), APP_NAME_W, static_cast<int>(std::wcslen(APP_NAME_W)));

    SelectObject(hdc, font_ui);
    SetTextColor(hdc, COL_TEXT_MUTED);
    const int ver_len = static_cast<int>(std::wcslen(APP_VERSION_DISPLAY));
    SIZE ver_sz{};
    GetTextExtentPoint32W(hdc, APP_VERSION_DISPLAY, ver_len, &ver_sz);
    TextOutW(hdc, s(450) - ver_sz.cx, s(16), APP_VERSION_DISPLAY, ver_len);

    HGDIOBJ old_pen   = SelectObject(hdc, pen_card);
    HGDIOBJ old_brush = SelectObject(hdc, brush_card);
    const int rad = s(10);

    RoundRect(hdc, s(18),  s(44), s(450), s(188), rad, rad);
    RoundRect(hdc, s(18), s(196), s(450), s(328), rad, rad);
    RoundRect(hdc, s(18), s(336), s(450), s(464), rad, rad);
    RoundRect(hdc, s(18), s(472), s(450), s(598), rad, rad);

    SelectObject(hdc, pen_status);
    SelectObject(hdc, brush_status);
    const int inset_rad = s(7);
    RoundRect(hdc, s(30), s(524), s(438), s(588), inset_rad, inset_rad);

    RECT line_rc{s(18), s(606), s(450), s(607)};
    FillRect(hdc, &line_rc, brush_hairline);

    SelectObject(hdc, font_section);
    SetTextColor(hdc, COL_TEXT_MUTED);
    TextOutW(hdc, s(32),  s(52), L"MONITORED METRICS",    17);
    TextOutW(hdc, s(32), s(204), L"OVERLAY & APPEARANCE", 20);
    TextOutW(hdc, s(32), s(344), L"POSITION",              8);
    TextOutW(hdc, s(32), s(480), L"SYSTEM & STATUS",      15);

    SelectObject(hdc, old_brush);
    SelectObject(hdc, old_pen);
    SelectObject(hdc, old_font);
    EndPaint(hwnd, &ps);
}

LRESULT OptionsControls::ctl_color(HDC hdc, HWND ctrl) const {
    const WORD id = static_cast<WORD>(GetDlgCtrlID(ctrl));
    if (id == ID_LBL_STATUS || id == ID_BTN_ENABLE_FPS) {
        SetTextColor(hdc, COL_TEXT_PRIMARY);
        SetBkColor(hdc, COL_STATUS_BG);
        return reinterpret_cast<LRESULT>(brush_status);
    }
    if (id == ID_BTN_TRAY || id == ID_BTN_EXIT) {
        SetTextColor(hdc, COL_TEXT_PRIMARY);
        SetBkColor(hdc, COL_CANVAS);
        return reinterpret_cast<LRESULT>(brush_canvas);
    }
    SetTextColor(hdc, COL_TEXT_PRIMARY);
    SetBkColor(hdc, COL_CARD);
    return reinterpret_cast<LRESULT>(brush_card);
}

void OptionsControls::refresh_monitor_list(int32_t selected_target) {
    if (!cmb_monitor) return;
    g_syncing.store(true, std::memory_order_seq_cst);

    SendMessageW(cmb_monitor, CB_RESETCONTENT, 0, 0);
    monitor_count = 0;

    auto add_item = [&](const wchar_t* label, int32_t value) {
        if (monitor_count >= MAX_MONITOR_ENTRIES) return;
        SendMessageW(cmb_monitor, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        monitor_values[monitor_count++] = value;
    };

    add_item(L"Primary Monitor", MONITOR_PRIMARY);
    add_item(L"Follow Active Game", MONITOR_ACTIVE_GAME);

    DisplayMonitorInfo mons[MONITOR_MAX_INDEX]{};
    const size_t n_mons = enumerate_display_monitors(mons, static_cast<size_t>(MONITOR_MAX_INDEX));
    for (size_t i = 0; i < n_mons; ++i) {
        add_item(mons[i].label.c_str(), mons[i].index);
    }

    size_t sel = 0;
    for (size_t i = 0; i < monitor_count; ++i) {
        if (monitor_values[i] == selected_target) {
            sel = i;
            break;
        }
    }
    SendMessageW(cmb_monitor, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
    g_syncing.store(false, std::memory_order_seq_cst);
}

void OptionsControls::sync_from_config(const AppConfig& cfg) const {
    g_syncing.store(true, std::memory_order_seq_cst);

    auto set_chk = [](HWND h, bool checked) {
        SendMessageW(h, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    };

    set_chk(chk_fps,            cfg.show_fps);
    set_chk(chk_fps_1pct_low,   cfg.show_fps_1pct_low);
    set_chk(chk_frametime,      cfg.show_frametime);
    set_chk(chk_cpu_usage,      cfg.show_cpu_usage);
    set_chk(chk_cpu_temp,       cfg.show_cpu_temp);
    set_chk(chk_sys_ram,        cfg.show_sys_ram);
    set_chk(chk_gpu_usage,      cfg.show_gpu_usage);
    set_chk(chk_gpu_vram,       cfg.show_gpu_vram);
    set_chk(chk_gpu_temp,       cfg.show_gpu_temp);

    set_chk(chk_overlay_vis,    cfg.overlay_visible);
    set_chk(chk_overlay_unlock, !cfg.overlay_locked);
    set_chk(chk_start_min,      cfg.start_minimized);
    set_chk(chk_run_startup,    cfg.run_at_startup);

    if (cmb_monitor && monitor_count > 0) {
        size_t mon_idx = 0;
        for (size_t i = 0; i < monitor_count; ++i) {
            if (monitor_values[i] == cfg.monitor_target) {
                mon_idx = i;
                break;
            }
        }
        SendMessageW(cmb_monitor, CB_SETCURSEL, static_cast<WPARAM>(mon_idx), 0);
    }

    SendMessageW(cmb_corner, CB_SETCURSEL, static_cast<WPARAM>(cfg.anchor_corner), 0);

    size_t ref_idx = 1;
    for (size_t i = 0; i < 4; ++i) {
        if (REFRESH_OPTIONS[i] == cfg.refresh_ms) { ref_idx = i; break; }
    }
    SendMessageW(cmb_refresh, CB_SETCURSEL, static_cast<WPARAM>(ref_idx), 0);

    const uint32_t clamped_z = std::clamp(cfg.zoom_pct, ZOOM_MIN_PCT, ZOOM_MAX_PCT);
    SendMessageW(trk_zoom, TBM_SETPOS, TRUE, static_cast<LPARAM>(clamped_z / 10));
    set_text_zoom(edt_zoom, clamped_z);

    set_text_i32(edt_pos_x, cfg.overlay_x);
    set_text_i32(edt_pos_y, cfg.overlay_y);

    SendMessageW(trk_bg_opacity, TBM_SETPOS, TRUE, static_cast<LPARAM>(cfg.bg_opacity_pct));
    set_text_i32(edt_bg_opacity, cfg.bg_opacity_pct);

    g_syncing.store(false, std::memory_order_seq_cst);
}

void OptionsControls::sync_zoom_controls(uint32_t zoom_pct) const {
    g_syncing.store(true, std::memory_order_seq_cst);
    const uint32_t clamped = std::clamp(zoom_pct, ZOOM_MIN_PCT, ZOOM_MAX_PCT);
    SendMessageW(trk_zoom, TBM_SETPOS, TRUE, static_cast<LPARAM>(clamped / 10));
    set_text_zoom(edt_zoom, clamped);
    g_syncing.store(false, std::memory_order_seq_cst);
}

void OptionsControls::sync_zoom_text(uint32_t zoom_pct) const {
    g_syncing.store(true, std::memory_order_seq_cst);
    set_text_zoom(edt_zoom, zoom_pct);
    g_syncing.store(false, std::memory_order_seq_cst);
}

uint32_t OptionsControls::read_zoom_slider_pct() const {
    LRESULT ticks = SendMessageW(trk_zoom, TBM_GETPOS, 0, 0);
    uint32_t pct = static_cast<uint32_t>(std::clamp<LRESULT>(ticks, 10, 40)) * 10u;
    return std::clamp(pct, ZOOM_MIN_PCT, ZOOM_MAX_PCT);
}

std::optional<uint32_t> OptionsControls::read_zoom_edit() const {
    auto s = read_edit_utf8(edt_zoom);
    return parse_zoom_input(s.view());
}

void OptionsControls::sync_position_fields(int32_t x, int32_t y, AnchorCorner anchor) const {
    g_syncing.store(true, std::memory_order_seq_cst);
    SendMessageW(cmb_corner, CB_SETCURSEL, static_cast<WPARAM>(anchor), 0);
    set_text_i32(edt_pos_x, x);
    set_text_i32(edt_pos_y, y);
    g_syncing.store(false, std::memory_order_seq_cst);
}

std::pair<std::optional<int32_t>, std::optional<int32_t>> OptionsControls::read_position_edits() const {
    auto parse_i32 = [](const SmallStr<256>& raw) -> std::optional<int32_t> {
        const char* p = raw.c_str();
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '\0') return std::nullopt;
        char* end = nullptr;
        long v = std::strtol(p, &end, 10);
        while (*end == ' ' || *end == '\t') ++end;
        if (end == p || *end != '\0') return std::nullopt;
        return static_cast<int32_t>(std::clamp<long>(v, -16000, 16000));
    };
    return {parse_i32(read_edit_utf8(edt_pos_x)), parse_i32(read_edit_utf8(edt_pos_y))};
}

void OptionsControls::sync_bg_opacity_controls(uint8_t pct) const {
    g_syncing.store(true, std::memory_order_seq_cst);
    SendMessageW(trk_bg_opacity, TBM_SETPOS, TRUE, static_cast<LPARAM>(pct));
    set_text_i32(edt_bg_opacity, pct);
    g_syncing.store(false, std::memory_order_seq_cst);
}

void OptionsControls::sync_bg_opacity_text(uint8_t pct) const {
    g_syncing.store(true, std::memory_order_seq_cst);
    set_text_i32(edt_bg_opacity, pct);
    g_syncing.store(false, std::memory_order_seq_cst);
}

uint8_t OptionsControls::read_bg_opacity_slider() const {
    LRESULT v = SendMessageW(trk_bg_opacity, TBM_GETPOS, 0, 0);
    return static_cast<uint8_t>(std::clamp<LRESULT>(v, 0, 100));
}

std::optional<uint8_t> OptionsControls::read_bg_opacity_edit() const {
    SmallStr<256> raw = read_edit_utf8(edt_bg_opacity);
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '%')) raw.pop_back();
    const char* p = raw.c_str();
    while (*p == ' ' || *p == '\t') ++p;
    if (*p == '\0') return std::nullopt;
    char* end = nullptr;
    long v = std::strtol(p, &end, 10);
    while (*end == ' ' || *end == '\t') ++end;
    if (end == p || *end != '\0') return std::nullopt;
    return static_cast<uint8_t>(std::clamp<long>(v, 0, 100));
}

void OptionsControls::read_into_config(AppConfig& cfg) const {
    auto is_chk = [](HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; };

    cfg.show_fps          = is_chk(chk_fps);
    cfg.show_fps_1pct_low = is_chk(chk_fps_1pct_low);
    cfg.show_frametime    = is_chk(chk_frametime);
    cfg.show_cpu_usage    = is_chk(chk_cpu_usage);
    cfg.show_cpu_temp     = is_chk(chk_cpu_temp);
    cfg.show_sys_ram      = is_chk(chk_sys_ram);
    cfg.show_gpu_usage    = is_chk(chk_gpu_usage);
    cfg.show_gpu_vram     = is_chk(chk_gpu_vram);
    cfg.show_gpu_temp     = is_chk(chk_gpu_temp);

    cfg.overlay_visible = is_chk(chk_overlay_vis);
    cfg.overlay_locked  = !is_chk(chk_overlay_unlock);
    cfg.start_minimized = is_chk(chk_start_min);
    cfg.run_at_startup  = is_chk(chk_run_startup);

    if (cmb_monitor) {
        LRESULT mon_sel = SendMessageW(cmb_monitor, CB_GETCURSEL, 0, 0);
        if (mon_sel >= 0 && static_cast<size_t>(mon_sel) < monitor_count) {
            cfg.monitor_target = monitor_values[static_cast<size_t>(mon_sel)];
        }
    }

    LRESULT corner_sel = SendMessageW(cmb_corner, CB_GETCURSEL, 0, 0);
    if (corner_sel >= 0) cfg.anchor_corner = anchor_from_u32(static_cast<uint32_t>(corner_sel));

    LRESULT ref_sel = SendMessageW(cmb_refresh, CB_GETCURSEL, 0, 0);
    if (ref_sel >= 0 && ref_sel < 4) cfg.refresh_ms = REFRESH_OPTIONS[ref_sel];

    cfg.zoom_pct = read_zoom_edit().value_or(read_zoom_slider_pct());

    auto [px, py] = read_position_edits();
    if (px.has_value() && py.has_value()) {
        cfg.overlay_x = *px;
        cfg.overlay_y = *py;
    }

    cfg.bg_opacity_pct = read_bg_opacity_edit().value_or(read_bg_opacity_slider());
    cfg.sanitize();
}

void OptionsControls::update_fps_permission_ui(FpsEngine engine) {
    const bool show_btn = (engine == FpsEngine::PermissionRequired);
    if (show_btn == showing_enable_btn) return;
    showing_enable_btn = show_btn;

    auto s = [&](int32_t v) { return (v * dpi) / 96; };
    if (lbl_status) {
        const int32_t w = show_btn ? 252 : 388;
        MoveWindow(lbl_status, s(40), s(530), s(w), s(52), TRUE);
    }
    if (btn_enable_fps) {
        ShowWindow(btn_enable_fps, show_btn ? SW_SHOW : SW_HIDE);
    }
}

SmallWStr<256> OptionsControls::format_status(const wchar_t* gpu_name, FpsEngine engine, const wchar_t* note) {
    SmallWStr<256> out(L"GPU: ");
    out.append(gpu_name ? gpu_name : L"Unknown GPU");
    out.append(L"\r\n");
    if (engine == FpsEngine::PermissionRequired) {
        out.append(fps_engine_description(engine));
    } else {
        out.append(L"Game FPS: ");
        out.append(fps_engine_description(engine));
    }
    if (note && note[0] != L'\0') {
        out.append(L"\r\n");
        out.append(note);
    }
    return out;
}

void OptionsControls::set_status_text(const wchar_t* text) const {
    SetWindowTextW(lbl_status, text);
}

void OptionsControls::destroy_resources() {
    auto del = [](auto& obj) {
        if (obj) { DeleteObject(obj); obj = nullptr; }
    };
    del(font_ui);
    del(font_title);
    del(font_section);
    del(font_bold);
    del(brush_canvas);
    del(brush_card);
    del(brush_status);
    del(brush_hairline);
    del(pen_card);
    del(pen_status);
}

} // namespace jfps
#endif
