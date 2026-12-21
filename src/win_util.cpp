#include "win_util.hpp"

#ifdef _WIN32
#include "config.hpp"
#include <sddl.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdint>
#include <cwchar>

namespace jfps {

namespace {

struct MonitorRectItem {
    bool is_primary = false;
    RECT monitor_rect{};
    RECT work_rect{};
};

struct MonitorEnumCtx {
    MonitorRectItem items[MONITOR_MAX_INDEX]{};
    size_t          count = 0;
};

BOOL CALLBACK enum_monitors_proc(HMONITOR hm, HDC, LPRECT, LPARAM lparam) {
    auto* ctx = reinterpret_cast<MonitorEnumCtx*>(lparam);
    if (!ctx || ctx->count >= static_cast<size_t>(MONITOR_MAX_INDEX)) {
        return FALSE;
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hm, &mi)) {
        MonitorRectItem& it = ctx->items[ctx->count++];
        it.is_primary   = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        it.monitor_rect = mi.rcMonitor;
        it.work_rect    = mi.rcWork;
    }
    return TRUE;
}

size_t collect_sorted_monitors(MonitorRectItem out[MONITOR_MAX_INDEX]) {
    MonitorEnumCtx ctx{};
    EnumDisplayMonitors(nullptr, nullptr, enum_monitors_proc, reinterpret_cast<LPARAM>(&ctx));
    std::sort(ctx.items, ctx.items + ctx.count, [](const MonitorRectItem& a, const MonitorRectItem& b) {
        if (a.is_primary != b.is_primary) return a.is_primary;
        if (a.monitor_rect.left != b.monitor_rect.left) return a.monitor_rect.left < b.monitor_rect.left;
        return a.monitor_rect.top < b.monitor_rect.top;
    });
    for (size_t i = 0; i < ctx.count; ++i) {
        out[i] = ctx.items[i];
    }
    return ctx.count;
}

RECT primary_work_area() {
    POINT origin{0, 0};
    HMONITOR hm = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    if (hm) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hm, &mi)) {
            return mi.rcWork;
        }
    }
    RECT work{0, 0, 1920, 1040};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    return work;
}

} // namespace

size_t enumerate_display_monitors(DisplayMonitorInfo* out, size_t max_out) {
    if (!out || max_out == 0) return 0;
    MonitorRectItem items[MONITOR_MAX_INDEX]{};
    const size_t count = std::min(collect_sorted_monitors(items), max_out);

    for (size_t i = 0; i < count; ++i) {
        const auto& it = items[i];
        const int32_t w = it.monitor_rect.right - it.monitor_rect.left;
        const int32_t h = it.monitor_rect.bottom - it.monitor_rect.top;
        wchar_t buf[96];
        if (it.is_primary) {
            wsprintfW(buf, L"Display %u (%dx%d, Primary)",
                      static_cast<unsigned>(i + 1), w, h);
        } else {
            wsprintfW(buf, L"Display %u (%dx%d)",
                      static_cast<unsigned>(i + 1), w, h);
        }
        out[i].index     = static_cast<int32_t>(i + 1);
        out[i].work_rect = it.work_rect;
        out[i].label.assign(buf);
    }
    return count;
}

RECT resolve_monitor_work_area(int32_t monitor_target, DWORD own_pid, std::optional<RECT>& last_active_work) {
    if (monitor_target == MONITOR_PRIMARY) {
        return primary_work_area();
    }
    if (monitor_target == MONITOR_ACTIVE_GAME) {
        HWND fg = GetForegroundWindow();
        if (fg) {
            DWORD pid = 0;
            GetWindowThreadProcessId(fg, &pid);
            if (pid != 0 && pid != own_pid) {
                HMONITOR hm = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
                if (hm) {
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(hm, &mi)) {
                        last_active_work = mi.rcWork;
                        return mi.rcWork;
                    }
                }
            }
        }
        if (last_active_work.has_value()) {
            return *last_active_work;
        }
        return primary_work_area();
    }
    if (monitor_target >= 1) {
        MonitorRectItem items[MONITOR_MAX_INDEX]{};
        const size_t count = collect_sorted_monitors(items);
        const size_t idx = static_cast<size_t>(monitor_target - 1);
        if (idx < count) {
            return items[idx].work_rect;
        }
    }
    return primary_work_area();
}

void apply_low_impact_process_hints() {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;
    using FnSetProcessInfo = BOOL (WINAPI*)(HANDLE, DWORD, LPVOID, DWORD);
    auto fn = reinterpret_cast<FnSetProcessInfo>(
        reinterpret_cast<uintptr_t>(GetProcAddress(k32, "SetProcessInformation")));
    if (!fn) return;

    // ProcessPowerThrottling (4): EcoQoS -> schedule on Efficiency cores (E-cores).
    struct PowerThrottlingStateLocal {
        ULONG Version;
        ULONG ControlMask;
        ULONG StateMask;
    };
    PowerThrottlingStateLocal pt{1u, 1u, 1u};
    fn(GetCurrentProcess(), 4u, &pt, sizeof(pt));

    // ProcessMemoryPriority (0): MEMORY_PRIORITY_LOW (2) -> let games keep RAM priority.
    struct MemoryPriorityInfoLocal {
        ULONG MemoryPriority;
    };
    MemoryPriorityInfoLocal mp{2u};
    fn(GetCurrentProcess(), 0u, &mp, sizeof(mp));
}

SmallWStr<256> utf8_to_wide(std::string_view s) {
    SmallWStr<256> out;
    if (s.empty()) return out;
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), 255);
    if (len > 0) {
        out.data()[len] = L'\0';
        out.len = static_cast<size_t>(len);
    }
    return out;
}

SmallStr<256> wide_to_utf8(std::wstring_view w) {
    SmallStr<256> out;
    if (w.empty()) return out;
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), 255, nullptr, nullptr);
    if (len > 0) {
        out.data()[len] = '\0';
        out.len = static_cast<size_t>(len);
    }
    return out;
}

SmallWStr<1024> current_exe_wide() {
    SmallWStr<1024> out;
    DWORD len = GetModuleFileNameW(nullptr, out.data(), 1023);
    if (len == 0 || len >= 1023) {
        out.clear();
        return out;
    }
    out.data()[len] = L'\0';
    out.len = static_cast<size_t>(len);
    return out;
}

bool is_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elev{};
    DWORD cb = sizeof(elev);
    bool ok = GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &cb) != 0 &&
              elev.TokenIsElevated != 0;
    CloseHandle(token);
    return ok;
}

SmallWStr<128> current_user_sid_string() {
    SmallWStr<128> out;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return out;
    }
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    if (needed == 0) {
        CloseHandle(token);
        return out;
    }
    HeapBuf<uint8_t> buf;
    if (buf.resize(needed) && GetTokenInformation(token, TokenUser, buf.data(), needed, &needed)) {
        const auto* user = reinterpret_cast<const TOKEN_USER*>(buf.data());
        LPWSTR sid_w = nullptr;
        if (user->User.Sid && ConvertSidToStringSidW(user->User.Sid, &sid_w) && sid_w) {
            out.assign(sid_w);
            LocalFree(sid_w);
        }
    }
    CloseHandle(token);
    return out;
}

bool grant_etw_permission_to_sid(const wchar_t* sid_str) {
    if (!sid_str || sid_str[0] == L'\0') return false;

    PSID target_sid = nullptr;
    if (!ConvertStringSidToSidW(sid_str, &target_sid) || !target_sid) {
        return false;
    }

    // Resolve the localized name of BUILTIN\Performance Log Users (S-1-5-32-559).
    BYTE group_sid_buf[SECURITY_MAX_SID_SIZE]{};
    DWORD group_sid_size = sizeof(group_sid_buf);
    wchar_t group_name[256]{};
    DWORD group_name_len = 256;
    wchar_t domain_name[256]{};
    DWORD domain_name_len = 256;
    SID_NAME_USE sid_use = SidTypeUnknown;

    bool ok = false;
    if (CreateWellKnownSid(WinBuiltinPerfLoggingUsersSid, nullptr, group_sid_buf, &group_sid_size) &&
        LookupAccountSidW(nullptr, group_sid_buf, group_name, &group_name_len,
                          domain_name, &domain_name_len, &sid_use)) {
        DynLib netapi = DynLib::load(L"netapi32.dll");
        if (netapi.valid()) {
            struct LocalGroupMembersInfo0 {
                PSID lgrmi0_sid;
            };
            using FnNetLocalGroupAddMembers = DWORD (WINAPI*)(LPCWSTR, LPCWSTR, DWORD, LPBYTE, DWORD);
            auto fn_add = netapi.symbol<FnNetLocalGroupAddMembers>("NetLocalGroupAddMembers");
            if (fn_add) {
                LocalGroupMembersInfo0 member{target_sid};
                const DWORD res = fn_add(nullptr, group_name, 0, reinterpret_cast<LPBYTE>(&member), 1);
                // NERR_Success (0) or ERROR_MEMBER_IN_ALIAS (1378)
                ok = (res == 0 || res == ERROR_MEMBER_IN_ALIAS);
            }
        }
    }

    LocalFree(target_sid);
    return ok;
}

bool relaunch_enable_game_fps() {
    auto exe = current_exe_wide();
    if (exe.empty()) return false;
    auto sid = current_user_sid_string();
    SmallWStr<160> args;
    if (!sid.empty()) {
        args.assign(L"--grant-fps-sid ");
        args.append(sid.c_str(), sid.size());
    }
    HINSTANCE res = ShellExecuteW(
        nullptr, L"runas", exe.c_str(),
        args.empty() ? nullptr : args.c_str(),
        nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
}

} // namespace jfps
#endif
