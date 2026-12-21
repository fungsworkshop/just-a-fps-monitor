#include "fps_monitor.hpp"

#include <algorithm>
#include <vector>

#ifdef _WIN32
#include <dwmapi.h>
#include <evntcons.h>
#include <evntrace.h>
#include <cstring>
#endif

namespace jfps {

namespace {

constexpr uint64_t WINDOW_NS             = 1000000000ULL;
constexpr uint64_t STALE_TIMEOUT_NS      = 2200000000ULL;
constexpr uint64_t MIN_FRAME_DELTA_NS    = 250000ULL;
constexpr uint64_t MIN_SPAN_FOR_RATE_NS  = 150000000ULL;
constexpr size_t   RING_MASK             = FpsCalculator::MAX_STORED_FRAMES - 1;
static_assert((FpsCalculator::MAX_STORED_FRAMES & RING_MASK) == 0, "MAX_STORED_FRAMES must be power of 2");

} // namespace

void FpsCalculator::record_frame(uint64_t ts_ns) {
    if (ring_.empty()) {
        ring_.resize(MAX_STORED_FRAMES);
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

std::optional<float> FpsCalculator::compute(uint64_t now_ns) {
    if (count_ == 0) return std::nullopt;
    const uint64_t last = ring_[(head_ + count_ - 1) & RING_MASK];
    if (now_ns > last && (now_ns - last) > STALE_TIMEOUT_NS) {
        clear();
        return std::nullopt;
    }

    const uint64_t cutoff = (last > WINDOW_NS) ? (last - WINDOW_NS) : 0;
    while (count_ > 0 && ring_[head_] < cutoff) {
        head_ = (head_ + 1) & RING_MASK;
        --count_;
    }

    if (count_ < 2) return std::nullopt;

    const uint64_t first = ring_[head_];
    const uint64_t span_ns = (last > first) ? (last - first) : 0;
    if (span_ns == 0) return std::nullopt;

    const double intervals = static_cast<double>(count_ - 1);
    const uint64_t idle_gap_ns = (now_ns > last) ? (now_ns - last) : 0;

    uint64_t denom_ns = 0;
    if (span_ns >= MIN_SPAN_FOR_RATE_NS) {
        denom_ns = span_ns;
    } else if (idle_gap_ns > 250000000ULL) {
        denom_ns = std::min<uint64_t>(span_ns + idle_gap_ns, WINDOW_NS);
    } else {
        return std::nullopt;
    }

    return static_cast<float>((intervals * 1000000000.0) / static_cast<double>(denom_ns));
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
    std::vector<std::pair<uint64_t, FpsCalculator>> swapchains;
    FpsCalculator fallback_calc;

    void clear() {
        swapchains.clear();
        fallback_calc.clear();
    }

    void record_swapchain(uint64_t swapchain, uint64_t ts_ns) {
        for (auto& [sc, calc] : swapchains) {
            if (sc == swapchain) {
                calc.record_frame(ts_ns);
                return;
            }
        }
        if (swapchains.size() >= 6) {
            swapchains.erase(swapchains.begin());
        }
        FpsCalculator calc;
        calc.record_frame(ts_ns);
        swapchains.emplace_back(swapchain, std::move(calc));
    }

    void record_fallback(uint64_t ts_ns) {
        fallback_calc.record_frame(ts_ns);
    }

    std::optional<float> compute(uint64_t now_ns) {
        std::optional<float> best;
        for (auto& [sc, calc] : swapchains) {
            if (auto fps = calc.compute(now_ns)) {
                if (!best.has_value() || *fps > *best) {
                    best = fps;
                }
            }
        }
        swapchains.erase(
            std::remove_if(swapchains.begin(), swapchains.end(),
                           [](const auto& p) { return p.second.empty(); }),
            swapchains.end());

        if (best.has_value()) return best;
        return fallback_calc.compute(now_ns);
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

std::vector<uint8_t> build_trace_properties_buf() {
    const size_t props_size = sizeof(EVENT_TRACE_PROPERTIES);
    const size_t name_bytes = (std::wcslen(ETW_SESSION_NAME) + 1) * sizeof(wchar_t);
    const size_t total_size = props_size + name_bytes + 64;
    std::vector<uint8_t> buf(total_size, 0);

    auto* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buf.data());
    props->Wnode.BufferSize    = static_cast<ULONG>(total_size);
    props->Wnode.Flags         = WNODE_FLAG_TRACED_GUID;
    props->Wnode.ClientContext = 1; // QPC clock
    props->BufferSize          = 64;
    props->MinimumBuffers      = 2;
    props->MaximumBuffers      = 8;
    props->FlushTimer          = 1;
    props->LogFileMode         = EVENT_TRACE_REAL_TIME_MODE;
    props->LoggerNameOffset    = static_cast<ULONG>(props_size);
    return buf;
}

void stop_named_session() {
    auto buf = build_trace_properties_buf();
    auto* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buf.data());
    ControlTraceW(0, ETW_SESSION_NAME, props, EVENT_TRACE_CONTROL_STOP);
}

DWORD WINAPI etw_consumer_thread(LPVOID param) {
    TRACEHANDLE h = static_cast<TRACEHANDLE>(reinterpret_cast<uintptr_t>(param));
    ProcessTrace(&h, 1, nullptr, nullptr);
    return 0;
}

} // namespace

std::optional<float> DwmFallback::sample() {
    DWM_TIMING_INFO info{};
    info.cbSize = sizeof(info);
    if (FAILED(DwmGetCompositionTimingInfo(nullptr, &info))) {
        return std::nullopt;
    }
    const uint64_t qpc = info.qpcVBlank;
    const uint64_t frames = info.cRefresh;
    std::optional<float> res;
    if (initialized && qpc > prev_qpc && frames >= prev_frames) {
        const double dt = static_cast<double>(qpc - prev_qpc) / static_cast<double>(qpc_freq);
        const uint64_t df = frames - prev_frames;
        if (dt > 0.15 && df > 0) {
            float fps = static_cast<float>(static_cast<double>(df) / dt);
            if (info.rateRefresh.uiDenominator > 0 && info.rateRefresh.uiNumerator > 0) {
                float max_hz = static_cast<float>(info.rateRefresh.uiNumerator) /
                               static_cast<float>(info.rateRefresh.uiDenominator);
                fps = std::min(fps, max_hz + 0.5f);
            }
            res = fps;
        }
    }
    prev_frames = frames;
    prev_qpc    = qpc;
    initialized = true;
    return res;
}

FpsMonitor::FpsMonitor() {
    own_pid_ = GetCurrentProcessId();
    const uint64_t freq = query_qpc_freq();
    etw_state().qpc_freq = freq;
    dwm_.qpc_freq = freq;
    if (try_start_etw()) {
        engine_ = FpsEngine::Etw;
    }
}

FpsMonitor::~FpsMonitor() {
    shutdown();
}

bool FpsMonitor::try_start_etw() {
    stop_named_session();

    auto props_buf = build_trace_properties_buf();
    auto* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(props_buf.data());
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

std::pair<std::optional<float>, FpsEngine> FpsMonitor::sample() {
    if (engine_ == FpsEngine::Etw) {
        refresh_foreground_pid();
        SharedEtwState& st = etw_state();
        const uint64_t now = st.now_ns();
        AcquireSRWLockExclusive(&st.lock);
        auto fps = st.tracker.compute(now);
        ReleaseSRWLockExclusive(&st.lock);
        return {fps, FpsEngine::Etw};
    }
    return {dwm_.sample(), FpsEngine::DwmFallback};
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
    } else {
        dwm_.reset();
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
