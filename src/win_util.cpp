#include "win_util.hpp"

#ifdef _WIN32
#include <sddl.h>
#include <shellapi.h>
#include <cstdint>
#include <vector>

namespace jfps {

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string wide_to_utf8(std::wstring_view w) {
    if (w.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring current_exe_wide() {
    wchar_t buf[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (len == 0 || len >= sizeof(buf) / sizeof(buf[0])) {
        return {};
    }
    return std::wstring(buf, len);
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

std::wstring current_user_sid_string() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return {};
    }
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    if (needed == 0) {
        CloseHandle(token);
        return {};
    }
    std::vector<uint8_t> buf(needed);
    std::wstring out;
    if (GetTokenInformation(token, TokenUser, buf.data(), needed, &needed)) {
        const auto* user = reinterpret_cast<const TOKEN_USER*>(buf.data());
        LPWSTR sid_w = nullptr;
        if (user->User.Sid && ConvertSidToStringSidW(user->User.Sid, &sid_w) && sid_w) {
            out = sid_w;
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
    std::wstring exe = current_exe_wide();
    if (exe.empty()) return false;
    std::wstring sid = current_user_sid_string();
    std::wstring args = sid.empty() ? L"" : (L"--grant-fps-sid " + sid);
    HINSTANCE res = ShellExecuteW(
        nullptr, L"runas", exe.c_str(),
        args.empty() ? nullptr : args.c_str(),
        nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
}

} // namespace jfps
#endif
