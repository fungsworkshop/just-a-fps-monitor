#pragma once

#ifdef _WIN32
#include "small_util.hpp"
#include <cstdint>
#include <optional>

namespace jfps {

struct SysSample {
    float                cpu_usage_pct = 0.0f;
    std::optional<float> cpu_temp_c;
    float                ram_used_gb   = 0.0f;
    float                ram_total_gb  = 0.0f;
    std::optional<float> hwinfo_gpu_temp_c;
};

class SysMonitor {
public:
    SysMonitor();
    ~SysMonitor();

    SysMonitor(const SysMonitor&) = delete;
    SysMonitor& operator=(const SysMonitor&) = delete;

    SysSample sample(bool need_cpu_temp, bool need_hwinfo_gpu_temp);

private:
    struct Impl;
    HeapBox<Impl> impl_;
};

} // namespace jfps
#endif
