#include "tray.hpp"

#ifdef _WIN32
#include "../version.hpp"
#include <cwchar>

namespace jfps {

namespace {
constexpr UINT TRAY_UID = 1;
}

HICON load_app_icon(HINSTANCE hinstance, int size_px) {
    HANDLE h = LoadImageW(hinstance, MAKEINTRESOURCEW(1), IMAGE_ICON, size_px, size_px, LR_DEFAULTCOLOR);
    if (h) return static_cast<HICON>(h);
    return LoadIconW(nullptr, IDI_APPLICATION);
}

TrayIcon::TrayIcon(HWND hwnd, HICON hicon) : hwnd_(hwnd), hicon_(hicon) {
    add(APP_NAME_W);
}

TrayIcon::~TrayIcon() {
    remove();
    if (hicon_) DestroyIcon(hicon_);
}

NOTIFYICONDATAW TrayIcon::build_nid(const wchar_t* tip) const {
    NOTIFYICONDATAW nid{};
    nid.cbSize           = sizeof(nid);
    nid.hWnd             = hwnd_;
    nid.uID              = TRAY_UID;
    nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY_ICON;
    nid.hIcon            = hicon_;
    if (tip) {
        std::wcsncpy(nid.szTip, tip, (sizeof(nid.szTip) / sizeof(nid.szTip[0])) - 1);
    }
    return nid;
}

void TrayIcon::add(const wchar_t* tip) {
    NOTIFYICONDATAW nid = build_nid(tip);
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        added_ = true;
        last_tip_.assign(tip ? tip : L"");
    }
}

void TrayIcon::update_tooltip(const wchar_t* tip) {
    if (!added_ || !tip) return;
    if (last_tip_ == tip) return;
    NOTIFYICONDATAW nid = build_nid(tip);
    if (Shell_NotifyIconW(NIM_MODIFY, &nid)) {
        last_tip_.assign(tip);
    }
}

void TrayIcon::remove() {
    if (!added_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd   = hwnd_;
    nid.uID    = TRAY_UID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    added_ = false;
}

void show_tray_context_menu(HWND hwnd, const AppConfig& cfg, bool needs_fps_permission) {
    HMENU hmenu = CreatePopupMenu();
    if (!hmenu) return;

    AppendMenuW(hmenu, MF_STRING, CMD_TRAY_OPTIONS, L"Options...");
    SetMenuDefaultItem(hmenu, static_cast<UINT>(CMD_TRAY_OPTIONS), FALSE);

    UINT ov_flags = MF_STRING | (cfg.overlay_visible ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(hmenu, ov_flags, CMD_TRAY_TOGGLE_OV, L"Show Overlay (Ctrl+Shift+O)");

    UINT lock_flags = MF_STRING | (cfg.overlay_locked ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(hmenu, lock_flags, CMD_TRAY_TOGGLE_LOCK, L"Lock Overlay Position");

    if (needs_fps_permission) {
        AppendMenuW(hmenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hmenu, MF_STRING, CMD_TRAY_ENABLE_FPS, L"Enable Game FPS...");
    }

    AppendMenuW(hmenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hmenu, MF_STRING, CMD_TRAY_EXIT, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(hmenu, TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(hmenu);
}

} // namespace jfps
#endif
