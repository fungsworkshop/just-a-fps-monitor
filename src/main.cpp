#ifdef _WIN32
#include "small_util.hpp"
#include "ui/app.hpp"
#include "win_util.hpp"
#include <windows.h>
#include <cwchar>

namespace {

void enable_per_monitor_dpi() {
    using FnSetDpiCtx = BOOL (WINAPI*)(HANDLE);
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
        auto fn = reinterpret_cast<FnSetDpiCtx>(
            reinterpret_cast<uintptr_t>(GetProcAddress(u32, "SetProcessDpiAwarenessContext")));
        if (fn) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4
            fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));
        }
    }
}

jfps::SmallWStr<128> parse_grant_sid_arg(const wchar_t* cmd_line) {
    jfps::SmallWStr<128> sid;
    if (!cmd_line) return sid;
    const wchar_t* flag = std::wcsstr(cmd_line, L"--grant-fps-sid");
    if (!flag) return sid;
    const wchar_t* p = flag + 15;
    while (*p == L' ' || *p == L'\t' || *p == L'=') ++p;
    if (*p == L'"') ++p;
    const wchar_t* start = p;
    while (*p && *p != L' ' && *p != L'\t' && *p != L'"') ++p;
    if (p == start) return sid;
    sid.assign(start, static_cast<size_t>(p - start));
    if (sid.size() < 4 || sid.c_str()[0] != L'S' || sid.c_str()[1] != L'-') {
        sid.clear();
    }
    return sid;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmd_line, int) {
    enable_per_monitor_dpi();
    jfps::apply_low_impact_process_hints();

    const auto grant_sid = parse_grant_sid_arg(cmd_line);
    bool fps_perm_granted = false;
    if (!grant_sid.empty() && jfps::is_elevated()) {
        fps_perm_granted = jfps::grant_etw_permission_to_sid(grant_sid.c_str());
    }

    // Wait briefly for the previous non-elevated instance to exit during an elevated handoff.
    HANDLE mutex = nullptr;
    const int max_attempts = grant_sid.empty() ? 1 : 25;
    for (int attempt = 0; attempt < max_attempts; ++attempt) {
        mutex = CreateMutexW(nullptr, FALSE, L"Local\\JustAFpsMonitorSingleInstanceMutex");
        if (!mutex || GetLastError() != ERROR_ALREADY_EXISTS) {
            break;
        }
        if (attempt + 1 < max_attempts) {
            CloseHandle(mutex);
            mutex = nullptr;
            Sleep(100);
        } else {
            jfps::focus_existing_instance();
            CloseHandle(mutex);
            return 0;
        }
    }

    bool start_minimized = false;
    if (cmd_line && grant_sid.empty()) {
        start_minimized = (std::wcsstr(cmd_line, L"--minimized") != nullptr) ||
                          (std::wcsstr(cmd_line, L"-m") != nullptr);
    }

    jfps::run_app(start_minimized, fps_perm_granted);

    if (mutex) CloseHandle(mutex);
    return 0;
}
#else
#include <cstdio>

int main() {
    std::fprintf(stderr,
        "Just a FPS monitor is a native Windows application (Win32 API / Registry / Systray / ETW).\n"
        "Cross-compile on Linux with: make windows\n");
    return 0;
}
#endif
