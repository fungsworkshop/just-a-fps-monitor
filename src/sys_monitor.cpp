#include "sys_monitor.hpp"

#ifdef _WIN32
#include "hwinfo_shm.hpp"
#include <windows.h>
#include <oleauto.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wbemidl.h>
#include <algorithm>
#include <vector>

namespace jfps {
namespace {

constexpr double BYTES_PER_GB = 1024.0 * 1024.0 * 1024.0;

constexpr CLSID kClsidWbemLocator = {
    0x4590f811, 0x1d3a, 0x11d0, {0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24}
};
constexpr IID kIidIWbemLocator = {
    0xdc12a687, 0x737f, 0x11cf, {0x88, 0x4d, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24}
};

inline uint64_t filetime_to_u64(FILETIME ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

class PdhThermalQuery {
public:
    static std::unique_ptr<PdhThermalQuery> try_open() {
        PDH_HQUERY query = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) return nullptr;
        PDH_HCOUNTER counter = nullptr;
        if (PdhAddEnglishCounterW(query, L"\\Thermal Zone Information(*)\\Temperature", 0, &counter) != ERROR_SUCCESS) {
            PdhCloseQuery(query);
            return nullptr;
        }
        PdhCollectQueryData(query);
        auto ptr = std::unique_ptr<PdhThermalQuery>(new PdhThermalQuery());
        ptr->query_ = query;
        ptr->counter_ = counter;
        ptr->buf_.resize(2048);
        return ptr;
    }

    ~PdhThermalQuery() {
        if (query_) PdhCloseQuery(query_);
    }

    std::optional<float> read_celsius() {
        if (PdhCollectQueryData(query_) != ERROR_SUCCESS) return std::nullopt;
        DWORD buf_size = static_cast<DWORD>(buf_.size());
        DWORD count = 0;
        PDH_STATUS st = PdhGetFormattedCounterArrayW(
            counter_, PDH_FMT_DOUBLE, &buf_size, &count,
            reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buf_.data()));
        if (st == static_cast<PDH_STATUS>(PDH_MORE_DATA)) {
            buf_.resize(buf_size);
            st = PdhGetFormattedCounterArrayW(
                counter_, PDH_FMT_DOUBLE, &buf_size, &count,
                reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buf_.data()));
        }
        if (st != ERROR_SUCCESS || count == 0) return std::nullopt;

        const auto* items = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W*>(buf_.data());
        std::optional<float> best;
        for (DWORD i = 0; i < count; ++i) {
            if (items[i].FmtValue.CStatus != 0) continue;
            float c = static_cast<float>(items[i].FmtValue.doubleValue - 273.15);
            if (c >= 10.0f && c <= 125.0f) {
                best = best.has_value() ? std::max(*best, c) : c;
            }
        }
        return best;
    }

private:
    PdhThermalQuery() = default;
    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER counter_ = nullptr;
    std::vector<uint8_t> buf_;
};

struct BstrGuard {
    BSTR ptr = nullptr;
    explicit BstrGuard(const wchar_t* s) : ptr(SysAllocString(s)) {}
    ~BstrGuard() { if (ptr) SysFreeString(ptr); }
    BstrGuard(const BstrGuard&) = delete;
    BstrGuard& operator=(const BstrGuard&) = delete;
};

class WmiTempClient {
public:
    enum class Source { HardwareMonitor, AcpiThermalZone };

    static std::unique_ptr<WmiTempClient> connect() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool com_init = SUCCEEDED(hr);

        IWbemLocator* locator = nullptr;
        if (FAILED(CoCreateInstance(kClsidWbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                    kIidIWbemLocator, reinterpret_cast<void**>(&locator))) || !locator) {
            if (com_init) CoUninitialize();
            return nullptr;
        }

        struct Candidate { const wchar_t* ns; Source src; };
        const Candidate candidates[] = {
            { L"ROOT\\LibreHardwareMonitor", Source::HardwareMonitor },
            { L"ROOT\\OpenHardwareMonitor",  Source::HardwareMonitor },
            { L"ROOT\\WMI",                  Source::AcpiThermalZone },
        };

        IWbemServices* services = nullptr;
        Source chosen = Source::AcpiThermalZone;
        for (const auto& c : candidates) {
            BstrGuard bns(c.ns);
            IWbemServices* svc = nullptr;
            if (SUCCEEDED(locator->ConnectServer(bns.ptr, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc)) && svc) {
                CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                                  RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
                services = svc;
                chosen = c.src;
                break;
            }
        }
        locator->Release();

        if (!services) {
            if (com_init) CoUninitialize();
            return nullptr;
        }
        auto ptr = std::unique_ptr<WmiTempClient>(new WmiTempClient());
        ptr->com_init_ = com_init;
        ptr->services_ = services;
        ptr->source_   = chosen;
        return ptr;
    }

    ~WmiTempClient() {
        if (services_) services_->Release();
        if (com_init_) CoUninitialize();
    }

    std::optional<float> read_celsius() const {
        const wchar_t* wql = (source_ == Source::HardwareMonitor)
            ? L"SELECT Value FROM Sensor WHERE SensorType='Temperature' AND (Name LIKE '%Package%' OR Name LIKE '%Tctl%' OR Name LIKE '%CPU%' OR Name LIKE '%Core Max%')"
            : L"SELECT CurrentTemperature FROM MSAcpi_ThermalZoneTemperature";
        const wchar_t* prop = (source_ == Source::HardwareMonitor) ? L"Value" : L"CurrentTemperature";

        BstrGuard lang(L"WQL");
        BstrGuard query(wql);
        IEnumWbemClassObject* enumerator = nullptr;
        if (FAILED(services_->ExecQuery(lang.ptr, query.ptr,
                                        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                        nullptr, &enumerator)) || !enumerator) {
            return std::nullopt;
        }

        std::optional<float> best;
        for (int i = 0; i < 16; ++i) {
            IWbemClassObject* obj = nullptr;
            ULONG returned = 0;
            if (FAILED(enumerator->Next(WBEM_INFINITE, 1, &obj, &returned)) || returned == 0 || !obj) {
                break;
            }
            VARIANT var;
            VariantInit(&var);
            if (SUCCEEDED(obj->Get(prop, 0, &var, nullptr, nullptr))) {
                std::optional<double> raw;
                if (var.vt == VT_R4)      raw = static_cast<double>(var.fltVal);
                else if (var.vt == VT_R8) raw = var.dblVal;
                else if (var.vt == VT_UI4) raw = static_cast<double>(var.ulVal);
                else if (var.vt == VT_I4) raw = static_cast<double>(var.lVal);

                if (raw.has_value()) {
                    float c = (source_ == Source::HardwareMonitor)
                        ? static_cast<float>(*raw)
                        : static_cast<float>((*raw / 10.0) - 273.15);
                    if (c >= 10.0f && c <= 125.0f) {
                        best = best.has_value() ? std::max(*best, c) : c;
                    }
                }
            }
            VariantClear(&var);
            obj->Release();
        }
        enumerator->Release();
        return best;
    }

private:
    WmiTempClient() = default;
    bool           com_init_ = false;
    IWbemServices* services_ = nullptr;
    Source         source_   = Source::AcpiThermalZone;
};

} // namespace

struct SysMonitor::Impl {
    static constexpr uint64_t TEMP_POLL_INTERVAL_MS   = 1000;
    static constexpr uint64_t HWINFO_RETRY_BACKOFF_MS = 5000;

    uint64_t prev_idle   = 0;
    uint64_t prev_kernel = 0;
    uint64_t prev_user   = 0;
    bool     has_cpu_prev = false;

    std::unique_ptr<PdhThermalQuery> pdh_thermal;
    bool                             pdh_attempted = false;
    uint8_t                          pdh_empty_streak = 0;
    std::unique_ptr<WmiTempClient>   wmi;
    bool                             wmi_attempted = false;
    std::optional<float>             last_cpu_temp;
    std::optional<float>             last_hwinfo_gpu_temp;
    uint64_t                         last_temp_poll_ms   = 0;
    uint64_t                         hwinfo_retry_at_ms  = 0;

    float sample_cpu() {
        FILETIME idle{}, kernel{}, user{};
        if (!GetSystemTimes(&idle, &kernel, &user)) return 0.0f;
        uint64_t i = filetime_to_u64(idle);
        uint64_t k = filetime_to_u64(kernel);
        uint64_t u = filetime_to_u64(user);
        float pct = 0.0f;
        if (has_cpu_prev) {
            uint64_t di = i - prev_idle;
            uint64_t dk = k - prev_kernel;
            uint64_t du = u - prev_user;
            uint64_t total = dk + du;
            if (total > 0) {
                uint64_t busy = (total > di) ? (total - di) : 0;
                pct = std::clamp(static_cast<float>(static_cast<double>(busy) * 100.0 / static_cast<double>(total)),
                                 0.0f, 100.0f);
            }
        }
        prev_idle = i;
        prev_kernel = k;
        prev_user = u;
        has_cpu_prev = true;
        return pct;
    }

    std::pair<float, float> sample_ram() const {
        MEMORYSTATUSEX st{};
        st.dwLength = sizeof(st);
        if (!GlobalMemoryStatusEx(&st) || st.ullTotalPhys == 0) return {0.0f, 0.0f};
        double total = static_cast<double>(st.ullTotalPhys) / BYTES_PER_GB;
        uint64_t used_bytes = (st.ullTotalPhys > st.ullAvailPhys) ? (st.ullTotalPhys - st.ullAvailPhys) : 0;
        double used = static_cast<double>(used_bytes) / BYTES_PER_GB;
        return {static_cast<float>(used), static_cast<float>(total)};
    }
};

SysMonitor::SysMonitor() : impl_(std::make_unique<Impl>()) {
    impl_->sample_cpu();
}

SysMonitor::~SysMonitor() = default;

SysSample SysMonitor::sample(bool need_cpu_temp, bool need_hwinfo_gpu_temp) {
    SysSample out;
    out.cpu_usage_pct = impl_->sample_cpu();
    auto [ram_used, ram_total] = impl_->sample_ram();
    out.ram_used_gb  = ram_used;
    out.ram_total_gb = ram_total;

    if (!need_cpu_temp && !need_hwinfo_gpu_temp) {
        return out;
    }

    const uint64_t now_ms = GetTickCount64();
    const bool due = (impl_->last_temp_poll_ms == 0) ||
                     (now_ms - impl_->last_temp_poll_ms >= Impl::TEMP_POLL_INTERVAL_MS);

    if (!due) {
        out.cpu_temp_c        = need_cpu_temp ? impl_->last_cpu_temp : std::nullopt;
        out.hwinfo_gpu_temp_c = need_hwinfo_gpu_temp ? impl_->last_hwinfo_gpu_temp : std::nullopt;
        return out;
    }
    impl_->last_temp_poll_ms = now_ms;

    if (now_ms >= impl_->hwinfo_retry_at_ms) {
        if (auto hw = read_hwinfo_temps()) {
            impl_->last_hwinfo_gpu_temp = hw->gpu_temp_c;
            out.hwinfo_gpu_temp_c       = hw->gpu_temp_c;
            if (need_cpu_temp && hw->cpu_temp_c.has_value()) {
                impl_->last_cpu_temp = hw->cpu_temp_c;
                out.cpu_temp_c       = hw->cpu_temp_c;
                return out;
            }
        } else {
            impl_->last_hwinfo_gpu_temp.reset();
            impl_->hwinfo_retry_at_ms = now_ms + Impl::HWINFO_RETRY_BACKOFF_MS;
        }
    }

    if (need_cpu_temp) {
        std::optional<float> t;
        if (!impl_->pdh_attempted) {
            impl_->pdh_attempted = true;
            impl_->pdh_thermal = PdhThermalQuery::try_open();
        }
        if (impl_->pdh_thermal) {
            t = impl_->pdh_thermal->read_celsius();
            if (t.has_value()) {
                impl_->pdh_empty_streak = 0;
            } else if (impl_->pdh_empty_streak < 3) {
                ++impl_->pdh_empty_streak;
            }
        }
        if (!t.has_value()) {
            if (!impl_->wmi_attempted) {
                impl_->wmi_attempted = true;
                impl_->wmi = WmiTempClient::connect();
            }
            if (impl_->wmi) {
                t = impl_->wmi->read_celsius();
                if (t.has_value() && impl_->pdh_thermal && impl_->pdh_empty_streak >= 3) {
                    // PDH thermal zone never produced valid data; free its handle and buffer.
                    impl_->pdh_thermal.reset();
                }
            }
        }
        if (t.has_value()) {
            impl_->last_cpu_temp = t;
        }
        out.cpu_temp_c = impl_->last_cpu_temp;
    }

    return out;
}

} // namespace jfps
#endif
