#pragma once

#ifdef _WIN32
#include "small_util.hpp"
#include <windows.h>
#include <cstdint>
#include <optional>
#include <string_view>

namespace jfps {

SmallWStr<256>  utf8_to_wide(std::string_view s);
SmallStr<256>   wide_to_utf8(std::wstring_view w);
SmallWStr<1024> current_exe_wide();

struct DisplayMonitorInfo {
    int32_t       index = 1; // 1-based (1 = Primary)
    RECT          work_rect{};
    SmallWStr<96> label;
};

size_t enumerate_display_monitors(DisplayMonitorInfo* out, size_t max_out);
RECT resolve_monitor_work_area(int32_t monitor_target, DWORD own_pid, std::optional<RECT>& last_active_work);

/// Opt the process into Windows Efficiency Mode (EcoQoS -> E-cores) and low memory priority
/// so games keep P-cores and physical RAM priority.
void apply_low_impact_process_hints();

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
SmallWStr<128> current_user_sid_string();
bool grant_etw_permission_to_sid(const wchar_t* sid_str);
bool relaunch_enable_game_fps();

} // namespace jfps
#endif
