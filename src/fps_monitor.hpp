#pragma once

#include "metrics.hpp"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <atomic>
#endif

namespace jfps {

/// Sliding-window frame timestamp calculator driven by kernel QPC timestamps.
/// Uses a fixed-capacity power-of-2 ring buffer (allocated lazily once) to avoid
/// per-frame heap allocations inside the real-time ETW callback.
class FpsCalculator {
public:
    static constexpr size_t MAX_STORED_FRAMES = 1024; // must be power of 2

    void clear() {
        head_  = 0;
        count_ = 0;
    }
    bool empty() const { return count_ == 0; }

    void record_frame(uint64_t ts_ns);
    std::optional<float> compute(uint64_t now_ns);

private:
    std::vector<uint64_t> ring_;
    size_t                head_  = 0;
    size_t                count_ = 0;
};

#ifdef _WIN32

struct DwmFallback {
    uint64_t qpc_freq = 10000000;
    uint64_t prev_frames = 0;
    uint64_t prev_qpc = 0;
    bool     initialized = false;

    void reset() { initialized = false; }
    std::optional<float> sample();
};

class FpsMonitor {
public:
    FpsMonitor();
    ~FpsMonitor();

    FpsMonitor(const FpsMonitor&) = delete;
    FpsMonitor& operator=(const FpsMonitor&) = delete;

    FpsEngine engine() const { return engine_; }
    std::pair<std::optional<float>, FpsEngine> sample();
    void pause();
    void shutdown();

private:
    bool try_start_etw();
    void refresh_foreground_pid() const;

    uint32_t              own_pid_ = 0;
    FpsEngine             engine_  = FpsEngine::DwmFallback;
    std::atomic<uint64_t> session_handle_{0};
    std::atomic<uint64_t> trace_handle_{UINT64_MAX};
    std::atomic<bool>     stopping_{false};
    HANDLE                etw_thread_ = nullptr;
    DwmFallback           dwm_;
};

#endif

} // namespace jfps
