#pragma once

#ifdef _WIN32
#include "../config.hpp"
#include "../small_util.hpp"
#include <windows.h>
#include <shellapi.h>

namespace jfps {

constexpr UINT   WM_TRAY_ICON            = WM_APP + 101;
constexpr UINT_PTR CMD_TRAY_OPTIONS      = 3001;
constexpr UINT_PTR CMD_TRAY_TOGGLE_OV    = 3002;
constexpr UINT_PTR CMD_TRAY_TOGGLE_LOCK  = 3003;
constexpr UINT_PTR CMD_TRAY_ENABLE_FPS   = 3004;
constexpr UINT_PTR CMD_TRAY_EXIT         = 3005;

HICON load_app_icon(HINSTANCE hinstance, int size_px);

class TrayIcon {
public:
    TrayIcon(HWND hwnd, HICON hicon);
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    void add(const wchar_t* tip);
    void update_tooltip(const wchar_t* tip);
    void remove();
    HWND hwnd() const { return hwnd_; }

private:
    NOTIFYICONDATAW build_nid(const wchar_t* tip) const;

    HWND           hwnd_  = nullptr;
    HICON          hicon_ = nullptr;
    bool           added_ = false;
    SmallWStr<128> last_tip_;
};

void show_tray_context_menu(HWND hwnd, const AppConfig& cfg, bool needs_fps_permission);

} // namespace jfps
#endif
