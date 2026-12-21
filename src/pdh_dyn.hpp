#pragma once

#ifdef _WIN32
#include "win_util.hpp"
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

namespace jfps {

/// Dynamically loaded pdh.dll function table so pdh.dll is never pulled in at startup
/// unless PDH thermal or WDDM GPU counters are actively requested.
struct PdhApi {
    using FnOpenQuery       = PDH_STATUS (WINAPI*)(LPCWSTR, DWORD_PTR, PDH_HQUERY*);
    using FnAddEnglish      = PDH_STATUS (WINAPI*)(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER*);
    using FnCollect         = PDH_STATUS (WINAPI*)(PDH_HQUERY);
    using FnGetFmtArray     = PDH_STATUS (WINAPI*)(PDH_HCOUNTER, DWORD, LPDWORD, LPDWORD, PPDH_FMT_COUNTERVALUE_ITEM_W);
    using FnCloseQuery      = PDH_STATUS (WINAPI*)(PDH_HQUERY);

    DynLib        lib;
    FnOpenQuery   open_query    = nullptr;
    FnAddEnglish  add_english   = nullptr;
    FnCollect     collect       = nullptr;
    FnGetFmtArray get_fmt_array = nullptr;
    FnCloseQuery  close_query   = nullptr;

    bool load() {
        if (valid()) return true;
        lib = DynLib::load(L"pdh.dll");
        if (!lib.valid()) return false;
        open_query    = lib.symbol<FnOpenQuery>("PdhOpenQueryW");
        add_english   = lib.symbol<FnAddEnglish>("PdhAddEnglishCounterW");
        collect       = lib.symbol<FnCollect>("PdhCollectQueryData");
        get_fmt_array = lib.symbol<FnGetFmtArray>("PdhGetFormattedCounterArrayW");
        close_query   = lib.symbol<FnCloseQuery>("PdhCloseQuery");
        if (!valid()) {
            lib.reset();
            return false;
        }
        return true;
    }

    bool valid() const {
        return lib.valid() && open_query && add_english && collect && get_fmt_array && close_query;
    }
};

} // namespace jfps
#endif
