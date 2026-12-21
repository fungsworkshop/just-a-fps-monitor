#pragma once

#ifdef _WIN32
#include <memory>
#include <optional>
#include <string>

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

    bool needs_hwinfo_temp() const;
    const std::string& gpu_name() const;
    GpuSample sample(std::optional<float> hwinfo_gpu_temp);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jfps
#endif
