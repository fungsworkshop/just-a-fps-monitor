#pragma once

#ifdef _WIN32
#include <windows.h>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jfps {

std::wstring utf8_to_wide(std::string_view s);
std::string  wide_to_utf8(std::wstring_view w);
std::wstring current_exe_wide();

struct DisplayMonitorInfo {
    int32_t      index = 1; // 1-based (1 = Primary)
    RECT         work_rect{};
    std::wstring label;
};

std::vector<DisplayMonitorInfo> enumerate_display_monitors();
RECT resolve_monitor_work_area(int32_t monitor_target, DWORD own_pid, std::optional<RECT>& last_active_work);

class DynLib {
public:
    DynLib() = default;
    explicit DynLib(HMODULE mod) : mod_(mod) {}
    ~DynLib() { reset(); }

    DynLib(const DynLib&) = delete;
    DynLib& operator=(const DynLib&) = delete;

    DynLib(DynLib&& o) noexcept : mod_(o.mod_) { o.mod_ = nullptr; }
    DynLib& operator=(DynLib&& o) noexcept {
        if (this != &o) {
            reset();
            mod_ = o.mod_;
            o.mod_ = nullptr;
        }
        return *this;
    }

    static DynLib load(const wchar_t* name) {
        return DynLib(LoadLibraryW(name));
    }

    bool valid() const { return mod_ != nullptr; }

    template <typename Fn>
    Fn symbol(const char* name) const {
        if (!mod_) return nullptr;
        return reinterpret_cast<Fn>(reinterpret_cast<uintptr_t>(GetProcAddress(mod_, name)));
    }

    void reset() {
        if (mod_) {
            FreeLibrary(mod_);
            mod_ = nullptr;
        }
    }

private:
    HMODULE mod_ = nullptr;
};

bool is_elevated();
std::wstring current_user_sid_string();
bool grant_etw_permission_to_sid(const wchar_t* sid_str);
bool relaunch_enable_game_fps();

} // namespace jfps
#endif
