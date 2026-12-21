#include "fps_monitor.hpp"

#include <algorithm>

#ifdef _WIN32
#include <evntcons.h>
#include <evntrace.h>
#include <cstring>
#endif

namespace jfps {

namespace {

constexpr uint64_t WINDOW_NS             = 1000000000ULL;
constexpr uint64_t LOW1_WINDOW_NS        = 2000000000ULL;
constexpr uint64_t STALE_TIMEOUT_NS      = 2200000000ULL;
constexpr uint64_t MIN_FRAME_DELTA_NS    = 250000ULL;
constexpr uint64_t MIN_SPAN_FOR_RATE_NS  = 150000000ULL;
constexpr size_t   RING_MASK             = FpsCalculator::MAX_STORED_FRAMES - 1;
static_assert((FpsCalculator::MAX_STORED_FRAMES & RING_MASK) == 0, "MAX_STORED_FRAMES must be power of 2");

} // namespace

void FpsCalculator::record_frame(uint64_t ts_ns) {
    if (ring_.empty()) {
        if (!ring_.resize(MAX_STORED_FRAMES)) return;
    }
    if (count_ > 0) {
        const uint64_t last = ring_[(head_ + count_ - 1) & RING_MASK];
        if (ts_ns <= last || (ts_ns - last) < MIN_FRAME_DELTA_NS) {
            return;
        }
    }
    if (count_ == MAX_STORED_FRAMES) {
        ring_[head_] = ts_ns;
        head_ = (head_ + 1) & RING_MASK;
    } else {
        ring_[(head_ + count_) & RING_MASK] = ts_ns;
        ++count_;
    }
}

FpsStats FpsCalculator::compute_stats(uint64_t now_ns, bool include_1pct_low) {
    FpsStats out;
    if (count_ == 0) return out;
    const uint64_t last = ring_[(head_ + count_ - 1) & RING_MASK];
    if (now_ns > last && (now_ns - last) > STALE_TIMEOUT_NS) {
        clear();
        return out;
    }

    // Retain up to 2s of history in the ring buffer for stable 1% Low calculations.
    const uint64_t retain_cutoff = (last > LOW1_WINDOW_NS) ? (last - LOW1_WINDOW_NS) : 0;
    while (count_ > 0 && ring_[head_] < retain_cutoff) {
        head_ = (head_ + 1) & RING_MASK;
        --count_;
    }

    if (count_ < 2) return out;

    // Average FPS over the trailing 1s window.
    const uint64_t avg_cutoff = (last > WINDOW_NS) ? (last - WINDOW_NS) : 0;
    size_t avg_start = 0;
    while (avg_start < count_ && ring_[(head_ + avg_start) & RING_MASK] < avg_cutoff) {
        ++avg_start;
    }
    const size_t avg_count = count_ - avg_start;
    if (avg_count < 2) return out;

    const uint64_t first = ring_[(head_ + avg_start) & RING_MASK];
    const uint64_t span_ns = (last > first) ? (last - first) : 0;
    if (span_ns == 0) return out;

    const double intervals = static_cast<double>(avg_count - 1);
    const uint64_t idle_gap_ns = (now_ns > last) ? (now_ns - last) : 0;

    uint64_t denom_ns = 0;
    if (span_ns >= MIN_SPAN_FOR_RATE_NS) {
        denom_ns = span_ns;
    } else if (idle_gap_ns > 250000000ULL) {
        denom_ns = std::min<uint64_t>(span_ns + idle_gap_ns, WINDOW_NS);
    } else {
        return out;
    }

    const float avg_fps = static_cast<float>((intervals * 1000000000.0) / static_cast<double>(denom_ns));
    if (avg_fps <= 0.0f) return out;

    out.fps           = avg_fps;
    out.frame_time_ms = 1000.0f / avg_fps;

    if (include_1pct_low && count_ >= 11) {
        uint64_t deltas[MAX_STORED_FRAMES];
        size_t m = 0;
        uint64_t prev_ts = ring_[head_];
        for (size_t i = 1; i < count_; ++i) {
            const uint64_t ts = ring_[(head_ + i) & RING_MASK];
            if (ts > prev_ts) {
                deltas[m++] = ts - prev_ts;
            }
            prev_ts = ts;
        }
        if (m >= 10) {
            const size_t k = std::max<size_t>(1, m / 100);
            const size_t split = m - k;
            std::nth_element(deltas, deltas + split, deltas + m);
            double slow_sum_ns = 0.0;
            for (size_t i = split; i < m; ++i) {
                slow_sum_ns += static_cast<double>(deltas[i]);
            }
            const double avg_slow_ns = slow_sum_ns / static_cast<double>(k);
            if (avg_slow_ns > 0.0) {
                const float low1 = static_cast<float>(1000000000.0 / avg_slow_ns);
                out.fps_1pct_low = std::min(low1, avg_fps);
            }
        }
    }

    return out;
}

#ifdef _WIN32

namespace {

constexpr const wchar_t* ETW_SESSION_NAME = L"JustAFpsMonitorEtwSession";

// Microsoft-Windows-DXGI {CA11C036-0102-4A2D-A6AD-F03CFED5D3C9}
constexpr GUID GUID_DXGI = {
    0xca11c036, 0x0102, 0x4a2d, {0xa6, 0xad, 0xf0, 0x3c, 0xfe, 0xd5, 0xd3, 0xc9}
};
// Microsoft-Windows-D3D9 {783ACA0A-790E-4D7F-8451-AA850511C6B9}
constexpr GUID GUID_D3D9 = {
    0x783aca0a, 0x790e, 0x4d7f, {0x84, 0x51, 0xaa, 0x85, 0x05, 0x11, 0xc6, 0xb9}
};
// Microsoft-Windows-DxgKrnl {802EC45A-1E99-4B83-9920-87C98277BA9D}
constexpr GUID GUID_DXGKRNL = {
    0x802ec45a, 0x1e99, 0x4b83, {0x99, 0x20, 0x87, 0xc9, 0x82, 0x77, 0xba, 0x9d}
};

constexpr uint16_t DXGI_PRESENT_START      = 42;
constexpr uint16_t DXGI_PRESENT_MPO_START  = 55;
constexpr uint32_t DXGI_PRESENT_TEST_FLAG  = 0x00000001u;
constexpr uint16_t D3D9_PRESENT_START      = 1;
constexpr uint16_t DXGKRNL_PRESENT_START   = 184;
constexpr uint64_t DXGKRNL_KEYWORD_BASE    = 0x01ULL;
constexpr uint64_t DXGKRNL_KEYWORD_PRESENT = 0x40ULL;

#ifndef PROCESS_TRACE_MODE_RAW_TIMESTAMP
#define PROCESS_TRACE_MODE_RAW_TIMESTAMP 0x00001000
#endif

inline bool guid_eq(const GUID& a, const GUID& b) {
    return std::memcmp(&a, &b, sizeof(GUID)) == 0;
}

inline uint64_t query_qpc() {
    LARGE_INTEGER v{};
    QueryPerformanceCounter(&v);
    return v.QuadPart > 0 ? static_cast<uint64_t>(v.QuadPart) : 0;
}

inline uint64_t query_qpc_freq() {
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    return f.QuadPart > 0 ? static_cast<uint64_t>(f.QuadPart) : 10000000ULL;
}

inline uint64_t qpc_to_ns(uint64_t qpc, uint64_t freq) {
    const uint64_t sec = qpc / freq;
    const uint64_t rem = qpc % freq;
    return sec * 1000000000ULL + (rem * 1000000000ULL) / freq;
}

struct PidFrameTracker {
    static constexpr size_t MAX_SWAPCHAINS = 6;
    struct SwapchainSlot {
        uint64_t      id = 0;
        FpsCalculator calc;
        bool          active = false;
    };

    SwapchainSlot slots[MAX_SWAPCHAINS];
    size_t        slot_count = 0;
    FpsCalculator fallback_calc;

    void clear() {
        for (size_t i = 0; i < MAX_SWAPCHAINS; ++i) {
            slots[i].active = false;
            slots[i].calc.clear();
        }
        slot_count = 0;
        fallback_calc.clear();
    }

    void record_swapchain(uint64_t swapchain, uint64_t ts_ns) {
        for (size_t i = 0; i < slot_count; ++i) {
            if (slots[i].active && slots[i].id == swapchain) {
                slots[i].calc.record_frame(ts_ns);
                return;
            }
        }
        if (slot_count >= MAX_SWAPCHAINS) {
            // Evict oldest slot (index 0) and shift down.
            for (size_t i = 1; i < MAX_SWAPCHAINS; ++i) {
                slots[i - 1].id     = slots[i].id;
                slots[i - 1].active = slots[i].active;
                slots[i - 1].calc   = std::move(slots[i].calc);
            }
            slot_count = MAX_SWAPCHAINS - 1;
        }
        auto& s = slots[slot_count++];
        s.id     = swapchain;
        s.active = true;
        s.calc.clear();
        s.calc.record_frame(ts_ns);
    }

    void record_fallback(uint64_t ts_ns) {
        fallback_calc.record_frame(ts_ns);
    }

    FpsStats compute(uint64_t now_ns, bool include_1pct_low) {
        FpsStats best;
        size_t write = 0;
        for (size_t i = 0; i < slot_count; ++i) {
            if (!slots[i].active) continue;
            FpsStats st = slots[i].calc.compute_stats(now_ns, include_1pct_low);
            if (st.fps.has_value() && (!best.fps.has_value() || *st.fps > *best.fps)) {
                best = st;
            }
            if (!slots[i].calc.empty()) {
                if (write != i) {
                    slots[write].id     = slots[i].id;
                    slots[write].active = true;
                    slots[write].calc   = std::move(slots[i].calc);
                }
                ++write;
            }
        }
        for (size_t i = write; i < slot_count; ++i) {
            slots[i].active = false;
            slots[i].calc.clear();
        }
        slot_count = write;

        if (best.fps.has_value()) return best;
        return fallback_calc.compute_stats(now_ns, include_1pct_low);
    }
};

struct SharedEtwState {
    uint64_t              qpc_freq = 10000000ULL;
    std::atomic<uint32_t> target_pid{0};
    std::atomic<uint32_t> dxgi_seen_pid{0};
    SRWLOCK               lock = SRWLOCK_INIT;
    PidFrameTracker       tracker;

    uint64_t now_ns() const { return qpc_to_ns(query_qpc(), qpc_freq); }
};

SharedEtwState& etw_state() {
    static SharedEtwState s;
    return s;
}

bool parse_dxgi_present_payload(const EVENT_RECORD* rec, uint64_t& swapchain, uint32_t& flags) {
    const size_t ptr_size = (rec->EventHeader.Flags & EVENT_HEADER_FLAG_64_BIT_HEADER) ? 8 : 4;
    if (!rec->UserData || rec->UserDataLength < ptr_size + 4) return false;
    const auto* data = static_cast<const uint8_t*>(rec->UserData);
    if (ptr_size == 8) {
        std::memcpy(&swapchain, data, sizeof(uint64_t));
    } else {
        uint32_t sc32 = 0;
        std::memcpy(&sc32, data, sizeof(uint32_t));
        swapchain = sc32;
    }
    std::memcpy(&flags, data + ptr_size, sizeof(uint32_t));
    return true;
}

void WINAPI etw_event_callback(PEVENT_RECORD record) {
    if (!record) return;
    SharedEtwState& st = etw_state();

    const uint32_t target_pid = st.target_pid.load(std::memory_order_relaxed);
    if (target_pid == 0 || record->EventHeader.ProcessId != target_pid) return;

    const int64_t raw_qpc = record->EventHeader.TimeStamp.QuadPart;
    if (raw_qpc <= 0) return;
    const uint64_t ts_ns = qpc_to_ns(static_cast<uint64_t>(raw_qpc), st.qpc_freq);

    const uint16_t event_id = record->EventHeader.EventDescriptor.Id;
    const GUID& provider    = record->EventHeader.ProviderId;

    if (guid_eq(provider, GUID_DXGI)) {
        if (event_id == DXGI_PRESENT_START || event_id == DXGI_PRESENT_MPO_START) {
            uint64_t sc = 1;
            uint32_t flags = 0;
            parse_dxgi_present_payload(record, sc, flags);
            if ((flags & DXGI_PRESENT_TEST_FLAG) != 0) return;
            st.dxgi_seen_pid.store(target_pid, std::memory_order_relaxed);
            AcquireSRWLockExclusive(&st.lock);
            st.tracker.record_swapchain(sc, ts_ns);
            ReleaseSRWLockExclusive(&st.lock);
        }
    } else if (guid_eq(provider, GUID_D3D9)) {
        if (event_id == D3D9_PRESENT_START) {
            st.dxgi_seen_pid.store(target_pid, std::memory_order_relaxed);
            AcquireSRWLockExclusive(&st.lock);
            st.tracker.record_swapchain(0xD3D9ULL, ts_ns);
            ReleaseSRWLockExclusive(&st.lock);
        }
    } else if (guid_eq(provider, GUID_DXGKRNL) && event_id == DXGKRNL_PRESENT_START &&
               st.dxgi_seen_pid.load(std::memory_order_relaxed) != target_pid) {
        AcquireSRWLockExclusive(&st.lock);
        st.tracker.record_fallback(ts_ns);
        ReleaseSRWLockExclusive(&st.lock);
    }
}

struct TracePropsBuf {
    alignas(EVENT_TRACE_PROPERTIES) uint8_t raw[sizeof(EVENT_TRACE_PROPERTIES) + 128]{};

    EVENT_TRACE_PROPERTIES* init() {
        std::memset(raw, 0, sizeof(raw));
        auto* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(raw);
        props->Wnode.BufferSize    = static_cast<ULONG>(sizeof(raw));
        props->Wnode.Flags         = WNODE_FLAG_TRACED_GUID;
        props->Wnode.ClientContext = 1; // QPC clock
        props->BufferSize          = 64;
        props->MinimumBuffers      = 2;
        props->MaximumBuffers      = 8;
        props->FlushTimer          = 1;
        props->LogFileMode         = EVENT_TRACE_REAL_TIME_MODE;
        props->LoggerNameOffset    = static_cast<ULONG>(sizeof(EVENT_TRACE_PROPERTIES));
        return props;
    }
};

void stop_named_session() {
    TracePropsBuf buf;
    ControlTraceW(0, ETW_SESSION_NAME, buf.init(), EVENT_TRACE_CONTROL_STOP);
}

DWORD WINAPI etw_consumer_thread(LPVOID param) {
    TRACEHANDLE h = static_cast<TRACEHANDLE>(reinterpret_cast<uintptr_t>(param));
    ProcessTrace(&h, 1, nullptr, nullptr);
    return 0;
}

} // namespace

FpsMonitor::FpsMonitor() {
    own_pid_ = GetCurrentProcessId();
    etw_state().qpc_freq = query_qpc_freq();
    if (try_start_etw()) {
        engine_ = FpsEngine::Etw;
    }
}

FpsMonitor::~FpsMonitor() {
    shutdown();
}

bool FpsMonitor::try_start_etw() {
    stop_named_session();

    TracePropsBuf props_buf;
    EVENT_TRACE_PROPERTIES* props = props_buf.init();
    TRACEHANDLE sess_handle = 0;

    if (StartTraceW(&sess_handle, ETW_SESSION_NAME, props) != ERROR_SUCCESS) {
        return false;
    }

    EnableTraceEx2(sess_handle, &GUID_DXGI, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                   TRACE_LEVEL_INFORMATION, 0, 0, 0, nullptr);
    EnableTraceEx2(sess_handle, &GUID_D3D9, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                   TRACE_LEVEL_INFORMATION, 0, 0, 0, nullptr);
    EnableTraceEx2(sess_handle, &GUID_DXGKRNL, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                   TRACE_LEVEL_INFORMATION, DXGKRNL_KEYWORD_BASE | DXGKRNL_KEYWORD_PRESENT, 0, 0, nullptr);

    wchar_t logger_name[64];
    std::wcsncpy(logger_name, ETW_SESSION_NAME, 63);
    logger_name[63] = L'\0';

    EVENT_TRACE_LOGFILEW logfile{};
    logfile.LoggerName          = logger_name;
    logfile.ProcessTraceMode    = PROCESS_TRACE_MODE_REAL_TIME |
                                  PROCESS_TRACE_MODE_EVENT_RECORD |
                                  PROCESS_TRACE_MODE_RAW_TIMESTAMP;
    logfile.EventRecordCallback = etw_event_callback;

    TRACEHANDLE th = OpenTraceW(&logfile);
    if (th == INVALID_PROCESSTRACE_HANDLE) {
        stop_named_session();
        return false;
    }

    session_handle_.store(static_cast<uint64_t>(sess_handle), std::memory_order_seq_cst);
    trace_handle_.store(static_cast<uint64_t>(th), std::memory_order_seq_cst);

    etw_thread_ = CreateThread(
        nullptr,
        256 * 1024,
        etw_consumer_thread,
        reinterpret_cast<LPVOID>(static_cast<uintptr_t>(th)),
        STACK_SIZE_PARAM_IS_A_RESERVATION,
        nullptr);
    if (!etw_thread_) {
        CloseTrace(th);
        stop_named_session();
        return false;
    }
    return true;
}

void FpsMonitor::refresh_foreground_pid() const {
    HWND fg = GetForegroundWindow();
    if (!fg) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == 0 || pid == own_pid_) return;

    SharedEtwState& st = etw_state();
    uint32_t prev = st.target_pid.exchange(pid, std::memory_order_relaxed);
    if (prev != pid) {
        st.dxgi_seen_pid.store(0, std::memory_order_relaxed);
        AcquireSRWLockExclusive(&st.lock);
        st.tracker.clear();
        ReleaseSRWLockExclusive(&st.lock);
    }
}

std::pair<FpsStats, FpsEngine> FpsMonitor::sample(bool include_1pct_low) {
    if (engine_ == FpsEngine::Etw) {
        refresh_foreground_pid();
        SharedEtwState& st = etw_state();
        const uint64_t now = st.now_ns();
        AcquireSRWLockExclusive(&st.lock);
        FpsStats stats = st.tracker.compute(now, include_1pct_low);
        ReleaseSRWLockExclusive(&st.lock);
        return {stats, FpsEngine::Etw};
    }
    return {FpsStats{}, engine_};
}

void FpsMonitor::pause() {
    if (engine_ == FpsEngine::Etw) {
        SharedEtwState& st = etw_state();
        if (st.target_pid.exchange(0, std::memory_order_relaxed) != 0) {
            st.dxgi_seen_pid.store(0, std::memory_order_relaxed);
            AcquireSRWLockExclusive(&st.lock);
            st.tracker.clear();
            ReleaseSRWLockExclusive(&st.lock);
        }
    }
}

void FpsMonitor::shutdown() {
    if (stopping_.exchange(true, std::memory_order_seq_cst)) return;
    uint64_t th = trace_handle_.exchange(UINT64_MAX, std::memory_order_seq_cst);
    uint64_t sh = session_handle_.exchange(0, std::memory_order_seq_cst);
    if (sh != 0) stop_named_session();
    if (th != UINT64_MAX) CloseTrace(static_cast<TRACEHANDLE>(th));
    if (etw_thread_) {
        WaitForSingleObject(etw_thread_, 3000);
        CloseHandle(etw_thread_);
        etw_thread_ = nullptr;
    }
}

#endif

} // namespace jfps
