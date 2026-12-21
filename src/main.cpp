#ifdef _WIN32
#include "ui/app.hpp"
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

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmd_line, int) {
    enable_per_monitor_dpi();

    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\JustAFpsMonitorSingleInstanceMutex");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        jfps::focus_existing_instance();
        CloseHandle(mutex);
        return 0;
    }

    bool start_minimized = false;
    if (cmd_line) {
        start_minimized = (std::wcsstr(cmd_line, L"--minimized") != nullptr) ||
                          (std::wcsstr(cmd_line, L"-m") != nullptr);
    }

    jfps::run_app(start_minimized);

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
