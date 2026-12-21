#include "gpu_monitor.hpp"

#ifdef _WIN32
#include "pdh_dyn.hpp"
#include "win_util.hpp"
#include <windows.h>
#include <dxgi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string_view>
#include <utility>

namespace jfps {
namespace {

constexpr double BYTES_PER_GB = 1024.0 * 1024.0 * 1024.0;

// ============================================================================
// 1. NVIDIA NVML (dynamically loaded from nvml.dll)
// ============================================================================
class NvmlBackend {
public:
    using NvmlReturn = int;
    using NvmlDevice = void*;
    static constexpr NvmlReturn NVML_SUCCESS = 0;
    static constexpr unsigned int NVML_TEMPERATURE_GPU = 0;

    struct NvmlUtilization { unsigned int gpu; unsigned int memory; };
    struct NvmlMemory      { uint64_t total; uint64_t free; uint64_t used; };

    using FnInit          = NvmlReturn (*)(void);
    using FnShutdown      = NvmlReturn (*)(void);
    using FnDeviceCount   = NvmlReturn (*)(unsigned int*);
    using FnDeviceByIndex = NvmlReturn (*)(unsigned int, NvmlDevice*);
    using FnDeviceName    = NvmlReturn (*)(NvmlDevice, char*, unsigned int);
    using FnUtilRates     = NvmlReturn (*)(NvmlDevice, NvmlUtilization*);
    using FnMemInfo       = NvmlReturn (*)(NvmlDevice, NvmlMemory*);
    using FnTemp          = NvmlReturn (*)(NvmlDevice, unsigned int, unsigned int*);

    SmallStr<128> name;

    NvmlBackend() = default;

    static HeapBox<NvmlBackend> try_init() {
        DynLib lib = DynLib::load(L"nvml.dll");
        if (!lib.valid()) {
            wchar_t pf[MAX_PATH] = L"C:\\Program Files";
            GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
            SmallWStr<MAX_PATH + 64> path(pf);
            path.append(L"\\NVIDIA Corporation\\NVSMI\\nvml.dll");
            lib = DynLib::load(path.c_str());
        }
        if (!lib.valid()) return nullptr;

        auto fn_init = lib.symbol<FnInit>("nvmlInit_v2");
        if (!fn_init) fn_init = lib.symbol<FnInit>("nvmlInit");
        auto fn_shutdown = lib.symbol<FnShutdown>("nvmlShutdown");
        auto fn_count = lib.symbol<FnDeviceCount>("nvmlDeviceGetCount_v2");
        if (!fn_count) fn_count = lib.symbol<FnDeviceCount>("nvmlDeviceGetCount");
        auto fn_by_idx = lib.symbol<FnDeviceByIndex>("nvmlDeviceGetHandleByIndex_v2");
        if (!fn_by_idx) fn_by_idx = lib.symbol<FnDeviceByIndex>("nvmlDeviceGetHandleByIndex");
        auto fn_name = lib.symbol<FnDeviceName>("nvmlDeviceGetName");
        auto fn_util = lib.symbol<FnUtilRates>("nvmlDeviceGetUtilizationRates");
        auto fn_mem  = lib.symbol<FnMemInfo>("nvmlDeviceGetMemoryInfo");
        auto fn_temp = lib.symbol<FnTemp>("nvmlDeviceGetTemperature");

        if (!fn_init || !fn_shutdown || !fn_count || !fn_by_idx || !fn_name || !fn_util || !fn_mem || !fn_temp) {
            return nullptr;
        }
        if (fn_init() != NVML_SUCCESS) return nullptr;

        unsigned int count = 0;
        if (fn_count(&count) != NVML_SUCCESS || count == 0) {
            fn_shutdown();
            return nullptr;
        }

        NvmlDevice best_dev = nullptr;
        uint64_t best_vram = 0;
        for (unsigned int i = 0; i < count; ++i) {
            NvmlDevice dev = nullptr;
            if (fn_by_idx(i, &dev) == NVML_SUCCESS && dev) {
                NvmlMemory mem{};
                uint64_t total = (fn_mem(dev, &mem) == NVML_SUCCESS) ? mem.total : 1;
                if (!best_dev || total > best_vram) {
                    best_dev = dev;
                    best_vram = total;
                }
            }
        }
        if (!best_dev) {
            fn_shutdown();
            return nullptr;
        }

        char name_buf[96]{};
        SmallStr<128> gpu_name("NVIDIA GPU");
        if (fn_name(best_dev, name_buf, sizeof(name_buf)) == NVML_SUCCESS) {
            name_buf[sizeof(name_buf) - 1] = '\0';
            SmallStr<128> s(name_buf);
            while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
            if (!s.empty()) gpu_name = s;
        }

        auto ptr = HeapBox<NvmlBackend>::make();
        if (!ptr) {
            fn_shutdown();
            return nullptr;
        }
        ptr->lib_         = std::move(lib);
        ptr->device_      = best_dev;
        ptr->name         = gpu_name;
        ptr->fn_shutdown_ = fn_shutdown;
        ptr->fn_util_     = fn_util;
        ptr->fn_mem_      = fn_mem;
        ptr->fn_temp_     = fn_temp;
        return ptr;
    }

    ~NvmlBackend() {
        if (fn_shutdown_) fn_shutdown_();
    }

    GpuSample sample() const {
        GpuSample out;
        NvmlUtilization util{};
        if (fn_util_(device_, &util) == NVML_SUCCESS) {
            out.gpu_usage_pct = std::clamp(static_cast<float>(util.gpu), 0.0f, 100.0f);
        }
        NvmlMemory mem{};
        if (fn_mem_(device_, &mem) == NVML_SUCCESS && mem.total > 0) {
            out.vram_used_gb  = static_cast<float>(static_cast<double>(mem.used) / BYTES_PER_GB);
            out.vram_total_gb = static_cast<float>(static_cast<double>(mem.total) / BYTES_PER_GB);
        }
        unsigned int temp = 0;
        if (fn_temp_(device_, NVML_TEMPERATURE_GPU, &temp) == NVML_SUCCESS) {
            out.gpu_temp_c = static_cast<float>(temp);
        }
        return out;
    }

private:
    DynLib      lib_;
    NvmlDevice  device_      = nullptr;
    FnShutdown  fn_shutdown_ = nullptr;
    FnUtilRates fn_util_     = nullptr;
    FnMemInfo   fn_mem_      = nullptr;
    FnTemp      fn_temp_     = nullptr;
};

// ============================================================================
// 2. AMD ADL (dynamically loaded from atiadlxx.dll)
// ============================================================================
void* adl_malloc_cdecl(int size) {
    return (size > 0) ? std::calloc(1, static_cast<size_t>(size)) : nullptr;
}

class AdlBackend {
public:
    using AdlContext = void*;
    using AdlAllocFn = void* (*)(int);
    static constexpr int ADL_OK = 0;
    static constexpr int ADL_PMLOG_MAX_SENSORS = 256;
    static constexpr int ADL_PMLOG_TEMPERATURE_EDGE = 3;
    static constexpr int ADL_PMLOG_INFO_ACTIVITY_GFX = 19;
    static constexpr int ADL_ODN_TEMP_EDGE = 1;

    struct AdapterInfo {
        int  size;
        int  adapter_index;
        char str_udid[256];
        int  bus_number;
        int  device_number;
        int  function_number;
        int  vendor_id;
        char adapter_name[256];
        char display_name[256];
        int  present;
        int  exist;
        char driver_path[256];
        char driver_path_ext[256];
        char pnp_string[256];
        int  os_display_index;
    };

    struct SingleSensorData { int supported; int value; };
    struct AdlPmLogDataOutput { int size; SingleSensorData sensors[ADL_PMLOG_MAX_SENSORS]; };
    struct AdlOdnPerformanceStatus {
        int core_clock, memory_clock, dcef_clock, gfx_clock, uvd_clock, vce_clock;
        int gpu_activity_percent;
        int current_core_perf_level, current_mem_perf_level, current_dcef_perf_level;
        int current_gfx_perf_level, uvd_perf_level, vce_perf_level;
        int current_bus_speed, current_bus_lanes, max_bus_lanes, vddc, vddci;
    };

    using FnMainCreate  = int (*)(AdlAllocFn, int, AdlContext*);
    using FnMainDestroy = int (*)(AdlContext);
    using FnNumAdapters = int (*)(AdlContext, int*);
    using FnAdapterInfo = int (*)(AdlContext, AdapterInfo*, int);
    using FnPmLogGet    = int (*)(AdlContext, int, AdlPmLogDataOutput*);
    using FnOdnTempGet  = int (*)(AdlContext, int, int, int*);
    using FnOdnPerfGet  = int (*)(AdlContext, int, AdlOdnPerformanceStatus*);

    AdlBackend() = default;

    static HeapBox<AdlBackend> try_init() {
        DynLib lib = DynLib::load(L"atiadlxx.dll");
        if (!lib.valid()) return nullptr;

        auto fn_create   = lib.symbol<FnMainCreate>("ADL2_Main_Control_Create");
        auto fn_destroy  = lib.symbol<FnMainDestroy>("ADL2_Main_Control_Destroy");
        auto fn_num      = lib.symbol<FnNumAdapters>("ADL2_Adapter_NumberOfAdapters_Get");
        auto fn_info     = lib.symbol<FnAdapterInfo>("ADL2_Adapter_AdapterInfo_Get");
        auto fn_pmlog    = lib.symbol<FnPmLogGet>("ADL2_New_QueryPMLogData_Get");
        auto fn_odn_temp = lib.symbol<FnOdnTempGet>("ADL2_OverdriveN_Temperature_Get");
        auto fn_odn_perf = lib.symbol<FnOdnPerfGet>("ADL2_OverdriveN_PerformanceStatus_Get");

        if (!fn_create || !fn_destroy || !fn_num || !fn_info) return nullptr;

        AdlContext ctx = nullptr;
        if (fn_create(adl_malloc_cdecl, 1, &ctx) != ADL_OK || !ctx) return nullptr;

        int count = 0;
        if (fn_num(ctx, &count) != ADL_OK || count <= 0) {
            fn_destroy(ctx);
            return nullptr;
        }

        HeapBuf<AdapterInfo> infos;
        if (!infos.resize(static_cast<size_t>(count))) {
            fn_destroy(ctx);
            return nullptr;
        }
        std::memset(infos.data(), 0, infos.size() * sizeof(AdapterInfo));
        if (fn_info(ctx, infos.data(), static_cast<int>(infos.size() * sizeof(AdapterInfo))) != ADL_OK) {
            fn_destroy(ctx);
            return nullptr;
        }

        int adapter_idx = -1;
        for (size_t i = 0; i < infos.size(); ++i) {
            const auto& info = infos[i];
            if (info.exist && (info.vendor_id == 1002 || info.vendor_id == 0x1002)) {
                adapter_idx = info.adapter_index;
                break;
            }
        }
        if (adapter_idx < 0) {
            for (size_t i = 0; i < infos.size(); ++i) {
                const auto& info = infos[i];
                if (info.exist) {
                    adapter_idx = info.adapter_index;
                    break;
                }
            }
        }
        if (adapter_idx < 0) {
            fn_destroy(ctx);
            return nullptr;
        }

        auto ptr = HeapBox<AdlBackend>::make();
        if (!ptr) {
            fn_destroy(ctx);
            return nullptr;
        }
        ptr->lib_         = std::move(lib);
        ptr->ctx_         = ctx;
        ptr->adapter_idx_ = adapter_idx;
        ptr->fn_destroy_  = fn_destroy;
        ptr->fn_pmlog_    = fn_pmlog;
        ptr->fn_odn_temp_ = fn_odn_temp;
        ptr->fn_odn_perf_ = fn_odn_perf;
        return ptr;
    }

    ~AdlBackend() {
        if (fn_destroy_ && ctx_) fn_destroy_(ctx_);
    }

    std::pair<std::optional<float>, std::optional<float>> sample() const {
        std::optional<float> gpu_pct;
        std::optional<float> gpu_temp;

        if (fn_pmlog_) {
            AdlPmLogDataOutput out{};
            out.size = sizeof(out);
            if (fn_pmlog_(ctx_, adapter_idx_, &out) == ADL_OK) {
                const auto& t = out.sensors[ADL_PMLOG_TEMPERATURE_EDGE];
                if (t.supported && t.value >= 5 && t.value <= 130) {
                    gpu_temp = static_cast<float>(t.value);
                }
                const auto& a = out.sensors[ADL_PMLOG_INFO_ACTIVITY_GFX];
                if (a.supported && a.value >= 0 && a.value <= 100) {
                    gpu_pct = static_cast<float>(a.value);
                }
            }
        }
        if (!gpu_temp.has_value() && fn_odn_temp_) {
            int milli_c = 0;
            if (fn_odn_temp_(ctx_, adapter_idx_, ADL_ODN_TEMP_EDGE, &milli_c) == ADL_OK) {
                float c = static_cast<float>(milli_c) / 1000.0f;
                if (c >= 5.0f && c <= 130.0f) gpu_temp = c;
            }
        }
        if (!gpu_pct.has_value() && fn_odn_perf_) {
            AdlOdnPerformanceStatus perf{};
            if (fn_odn_perf_(ctx_, adapter_idx_, &perf) == ADL_OK) {
                gpu_pct = std::clamp(static_cast<float>(perf.gpu_activity_percent), 0.0f, 100.0f);
            }
        }
        return {gpu_pct, gpu_temp};
    }

private:
    DynLib        lib_;
    AdlContext    ctx_         = nullptr;
    int           adapter_idx_ = 0;
    FnMainDestroy fn_destroy_  = nullptr;
    FnPmLogGet    fn_pmlog_    = nullptr;
    FnOdnTempGet  fn_odn_temp_ = nullptr;
    FnOdnPerfGet  fn_odn_perf_ = nullptr;
};

// ============================================================================
// 3. Universal DXGI Adapter Info + Lazy PDH WDDM 2.0+ GPU Counters
// ============================================================================
constexpr IID kIidIDXGIFactory1 = {
    0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}
};

struct PrimaryAdapter {
    SmallStr<128> name;
    LUID          luid{};
    float         total_vram_gb = 0.0f;
};

std::optional<PrimaryAdapter> detect_primary_adapter() {
    DynLib lib = DynLib::load(L"dxgi.dll");
    if (!lib.valid()) return std::nullopt;
    using FnCreateFactory1 = HRESULT (WINAPI*)(REFIID, void**);
    auto create_factory = lib.symbol<FnCreateFactory1>("CreateDXGIFactory1");
    if (!create_factory) return std::nullopt;

    IDXGIFactory1* factory = nullptr;
    if (FAILED(create_factory(kIidIDXGIFactory1, reinterpret_cast<void**>(&factory))) || !factory) {
        return std::nullopt;
    }

    std::optional<PrimaryAdapter> best;
    uint64_t best_score = 0;
    for (UINT i = 0; i < 16; ++i) {
        IDXGIAdapter1* adapter = nullptr;
        if (FAILED(factory->EnumAdapters1(i, &adapter)) || !adapter) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc))) {
            bool is_sw = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
            if (!is_sw) {
                uint64_t vram = static_cast<uint64_t>(desc.DedicatedVideoMemory);
                uint64_t score = (vram > 0) ? vram : static_cast<uint64_t>(desc.SharedSystemMemory);
                if (!best.has_value() || score > best_score) {
                    best_score = score;
                    PrimaryAdapter pa;
                    auto utf8 = wide_to_utf8(desc.Description);
                    pa.name.assign(utf8.view());
                    while (!pa.name.empty() && pa.name.back() == ' ') pa.name.pop_back();
                    pa.luid = desc.AdapterLuid;
                    pa.total_vram_gb = static_cast<float>(static_cast<double>(vram) / BYTES_PER_GB);
                    best = pa;
                }
            }
        }
        adapter->Release();
    }
    factory->Release();
    return best;
}

inline bool contains_ascii_ci_w(std::wstring_view haystack, std::wstring_view needle_lower) {
    if (needle_lower.empty() || haystack.size() < needle_lower.size()) return false;
    const size_t limit = haystack.size() - needle_lower.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle_lower.size(); ++j) {
            wchar_t h = haystack[i + j];
            if (h >= L'A' && h <= L'Z') h = static_cast<wchar_t>(h + 32);
            if (h != needle_lower[j]) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

class PdhGpuCounters {
public:
    PdhGpuCounters() = default;

    static HeapBox<PdhGpuCounters> try_open(std::optional<LUID> luid) {
        PdhApi api;
        if (!api.load()) return nullptr;

        PDH_HQUERY query = nullptr;
        if (api.open_query(nullptr, 0, &query) != ERROR_SUCCESS) return nullptr;

        PDH_HCOUNTER c3d = nullptr;
        bool ok3d = api.add_english(query, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &c3d) == ERROR_SUCCESS;

        PDH_HCOUNTER cvram = nullptr;
        bool okvram = api.add_english(query, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &cvram) == ERROR_SUCCESS;

        if (!ok3d && !okvram) {
            api.close_query(query);
            return nullptr;
        }
        api.collect(query);

        auto ptr = HeapBox<PdhGpuCounters>::make();
        if (!ptr) {
            api.close_query(query);
            return nullptr;
        }
        ptr->api_          = std::move(api);
        ptr->query_        = query;
        ptr->counter_3d_   = ok3d ? c3d : nullptr;
        ptr->counter_vram_ = okvram ? cvram : nullptr;
        ptr->buf_.resize(8192);
        if (luid.has_value()) {
            wchar_t flt[48];
            wsprintfW(flt, L"luid_0x%08x_0x%08x",
                      static_cast<unsigned int>(luid->HighPart),
                      static_cast<unsigned int>(luid->LowPart));
            ptr->luid_filter_.assign(flt);
        }
        return ptr;
    }

    ~PdhGpuCounters() {
        if (query_ && api_.close_query) api_.close_query(query_);
    }

    std::pair<std::optional<float>, std::optional<float>> sample() {
        if (api_.collect(query_) != ERROR_SUCCESS) return {std::nullopt, std::nullopt};
        std::optional<float> usage;
        if (auto v = collect_sum(counter_3d_)) {
            usage = std::clamp(static_cast<float>(*v), 0.0f, 100.0f);
        }
        std::optional<float> vram;
        if (auto b = collect_sum(counter_vram_)) {
            vram = static_cast<float>(*b / BYTES_PER_GB);
        }
        return {usage, vram};
    }

private:
    std::optional<double> collect_sum(PDH_HCOUNTER counter) {
        if (!counter) return std::nullopt;
        DWORD buf_size = static_cast<DWORD>(buf_.size());
        DWORD count = 0;
        PDH_STATUS st = api_.get_fmt_array(
            counter, PDH_FMT_DOUBLE, &buf_size, &count,
            reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buf_.data()));
        if (st == static_cast<PDH_STATUS>(PDH_MORE_DATA)) {
            if (!buf_.resize(buf_size)) return std::nullopt;
            st = api_.get_fmt_array(
                counter, PDH_FMT_DOUBLE, &buf_size, &count,
                reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buf_.data()));
        }
        if (st != ERROR_SUCCESS || count == 0) return std::nullopt;

        const auto* items = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W*>(buf_.data());
        double filtered_sum = 0.0;
        bool   filtered_any = false;
        double total_sum = 0.0;
        bool   total_any = false;

        for (DWORD i = 0; i < count; ++i) {
            if (items[i].FmtValue.CStatus != 0) continue;
            double val = items[i].FmtValue.doubleValue;
            if (!std::isfinite(val) || val < 0.0) continue;
            total_sum += val;
            total_any = true;

            if (!luid_filter_.empty() && items[i].szName) {
                size_t len = 0;
                while (len < 256 && items[i].szName[len] != L'\0') ++len;
                if (contains_ascii_ci_w(std::wstring_view(items[i].szName, len), luid_filter_.view())) {
                    filtered_sum += val;
                    filtered_any = true;
                }
            }
        }
        if (filtered_any) return filtered_sum;
        if (total_any) return total_sum;
        return std::nullopt;
    }

    PdhApi           api_;
    PDH_HQUERY       query_        = nullptr;
    PDH_HCOUNTER     counter_3d_   = nullptr;
    PDH_HCOUNTER     counter_vram_ = nullptr;
    SmallWStr<48>    luid_filter_;
    HeapBuf<uint8_t> buf_;
};

} // namespace

struct GpuMonitor::Impl {
    bool                    initialized = false;
    HeapBox<NvmlBackend>    nvml;
    HeapBox<AdlBackend>     adl;
    SmallStr<128>           dxgi_name{"Not active (GPU metrics off)"};
    std::optional<float>    dxgi_total_vram_gb;
    HeapBox<PdhGpuCounters> pdh;
};

GpuMonitor::GpuMonitor() : impl_(HeapBox<Impl>::make()) {}

GpuMonitor::~GpuMonitor() = default;

bool GpuMonitor::is_initialized() const {
    return impl_ && impl_->initialized;
}

bool GpuMonitor::ensure_initialized() {
    if (!impl_) return false;
    if (impl_->initialized) return true;
    impl_->initialized = true;
    impl_->dxgi_name.assign("Unknown GPU");

    impl_->nvml = NvmlBackend::try_init();
    if (!impl_->nvml) {
        auto dxgi = detect_primary_adapter();
        impl_->adl = AdlBackend::try_init();

        std::optional<LUID> luid;
        if (dxgi.has_value()) {
            if (!dxgi->name.empty()) impl_->dxgi_name = dxgi->name;
            luid = dxgi->luid;
            if (dxgi->total_vram_gb > 0.0f) impl_->dxgi_total_vram_gb = dxgi->total_vram_gb;
        }
        impl_->pdh = PdhGpuCounters::try_open(luid);
    }
    return true;
}

void GpuMonitor::release() {
    if (!impl_ || !impl_->initialized) return;
    impl_->nvml.reset();
    impl_->adl.reset();
    impl_->pdh.reset();
    impl_->dxgi_total_vram_gb.reset();
    impl_->dxgi_name.assign("Not active (GPU metrics off)");
    impl_->initialized = false;
}

bool GpuMonitor::needs_hwinfo_temp() const {
    return impl_ && impl_->initialized && !impl_->nvml && !impl_->adl;
}

const char* GpuMonitor::gpu_name() const {
    if (!impl_) return "Unknown GPU";
    return impl_->nvml ? impl_->nvml->name.c_str() : impl_->dxgi_name.c_str();
}

GpuSample GpuMonitor::sample(std::optional<float> hwinfo_gpu_temp) {
    GpuSample out;
    if (!impl_ || !impl_->initialized) return out;
    out.vram_total_gb = impl_->dxgi_total_vram_gb;

    if (impl_->nvml) {
        auto s = impl_->nvml->sample();
        out.gpu_usage_pct = s.gpu_usage_pct;
        out.vram_used_gb  = s.vram_used_gb;
        if (s.vram_total_gb.has_value()) out.vram_total_gb = s.vram_total_gb;
        out.gpu_temp_c = s.gpu_temp_c;
    } else {
        if (impl_->adl) {
            auto [u, t] = impl_->adl->sample();
            out.gpu_usage_pct = u;
            out.gpu_temp_c    = t;
        }
        if (impl_->pdh) {
            auto [u, vu] = impl_->pdh->sample();
            if (!out.gpu_usage_pct.has_value()) out.gpu_usage_pct = u;
            if (!out.vram_used_gb.has_value())  out.vram_used_gb  = vu;
        }
    }

    if (!out.gpu_temp_c.has_value()) {
        out.gpu_temp_c = hwinfo_gpu_temp;
    }
    return out;
}

} // namespace jfps
#endif
