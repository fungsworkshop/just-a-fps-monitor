#pragma once

#ifdef _WIN32
#include "small_util.hpp"
#include <optional>

namespace jfps {

struct GpuSample {
    std::optional<float> gpu_usage_pct;
    std::optional<float> vram_used_gb;
    std::optional<float> vram_total_gb;
    std::optional<float> gpu_temp_c;
};

class GpuMonitor {
public:
    GpuMonitor();
    ~GpuMonitor();

    GpuMonitor(const GpuMonitor&) = delete;
    GpuMonitor& operator=(const GpuMonitor&) = delete;

    /// Lazily initializes GPU telemetry DLLs (NVML / DXGI / ADL / PDH) only when GPU metrics are active.
    bool ensure_initialized();
    /// Unloads GPU telemetry backends when all GPU metrics are turned off to save RAM.
    void release();
    bool is_initialized() const;

    bool needs_hwinfo_temp() const;
    const char* gpu_name() const;
    GpuSample sample(std::optional<float> hwinfo_gpu_temp);

private:
    struct Impl;
    HeapBox<Impl> impl_;
};

} // namespace jfps
#endif
