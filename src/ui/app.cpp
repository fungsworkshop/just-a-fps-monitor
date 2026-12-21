#include "app.hpp"

#ifdef _WIN32
#include "../config.hpp"
#include "../fps_monitor.hpp"
#include "../gpu_monitor.hpp"
#include "../metrics.hpp"
#include "../small_util.hpp"
#include "../sys_monitor.hpp"
#include "../version.hpp"
#include "../win_util.hpp"
#include "options.hpp"
#include "overlay.hpp"
#include "tray.hpp"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwchar>
#include <optional>
#include <utility>

namespace jfps {
namespace {

constexpr const wchar_t* MAIN_CLASS = L"JustAFpsMonitorMainWindowClass";
constexpr UINT WM_METRICS_READY     = WM_APP + 102;
constexpr UINT WM_SHOW_EXISTING     = WM_APP + 103;
constexpr int  HOTKEY_TOGGLE_OV     = 1;
constexpr UINT VK_O_KEY             = 0x4F;
constexpr int32_t POS_NUDGE_STEP    = 20;

struct TipKey {
    std::optional<uint32_t> fps;
    uint32_t cpu = 0;
    uint32_t ram_used = 0;
    uint32_t ram_total = 0;
    bool operator==(const TipKey& o) const = default;
};

struct WorkerShared {
    SRWLOCK               metrics_lock = SRWLOCK_INIT;
    MetricsSnapshot       metrics{};
    SmallWStr<128>        gpu_name{};
    std::atomic<uint32_t> refresh_ms{0};
    std::atomic<bool>     overlay_active{false};
    std::atomic<bool>     need_fps{false};
    std::atomic<bool>     need_fps_1pct_low{false};
    std::atomic<bool>     need_cpu_temp{false};
    std::atomic<bool>     need_gpu{false};

    SRWLOCK            wake_lock = SRWLOCK_INIT;
    CONDITION_VARIABLE wake_cv   = CONDITION_VARIABLE_INIT;
    bool               stop      = false;

    void notify() {
        WakeConditionVariable(&wake_cv);
    }

    void request_stop() {
        AcquireSRWLockExclusive(&wake_lock);
        stop = true;
        ReleaseSRWLockExclusive(&wake_lock);
        WakeConditionVariable(&wake_cv);
    }
};

struct UiState {
    UINT                   taskbar_created_msg = 0;
    AppConfig              cfg{};
    SmallWStr<128>         status_note{};
    SmallWStr<256>         last_status_text{};
    std::optional<TipKey>  last_tip_key{};
    uint64_t               last_tip_ms         = 0;
    bool                   has_controls        = false;
    OptionsControls        controls{};
    HeapBox<OverlayWindow> overlay{};
    HeapBox<TrayIcon>      tray{};
    WorkerShared           worker{};
};

UiState g_ui;

inline UiState& ui() {
    return g_ui;
}

std::pair<MetricsSnapshot, SmallWStr<128>> read_latest_metrics() {
    auto& w = ui().worker;
    AcquireSRWLockShared(&w.metrics_lock);
    MetricsSnapshot snap = w.metrics;
    SmallWStr<128> gpu = w.gpu_name;
    ReleaseSRWLockShared(&w.metrics_lock);
    return {snap, gpu};
}

void sync_worker_atomics(const AppConfig& cfg) {
    auto& w = ui().worker;
    const uint32_t prev_ms   = w.refresh_ms.exchange(cfg.refresh_ms, std::memory_order_relaxed);
    const bool active        = cfg.overlay_visible && cfg.any_metric_enabled();
    const bool prev_active   = w.overlay_active.exchange(active, std::memory_order_relaxed);
    const bool want_fps      = cfg.any_fps_metric_enabled();
    const bool prev_fps      = w.need_fps.exchange(want_fps, std::memory_order_relaxed);
    const bool prev_1pct_low = w.need_fps_1pct_low.exchange(cfg.show_fps_1pct_low, std::memory_order_relaxed);
    const bool want_gpu      = cfg.show_gpu_usage || cfg.show_gpu_vram || cfg.show_gpu_temp;
    const bool prev_gpu      = w.need_gpu.exchange(want_gpu, std::memory_order_relaxed);
    w.need_cpu_temp.store(cfg.show_cpu_temp, std::memory_order_relaxed);
    if (prev_ms != cfg.refresh_ms || (!prev_active && active) ||
        (!prev_fps && want_fps) || (!prev_1pct_low && cfg.show_fps_1pct_low) ||
        (prev_gpu != want_gpu)) {
        w.notify();
    }
}

void refresh_status_if_visible(HWND hwnd, const MetricsSnapshot& snap, const SmallWStr<128>& gpu) {
    if (!ui().has_controls) return;
    ui().controls.update_fps_permission_ui(snap.fps_engine);
    if (!is_options_visible(hwnd)) return;
    const wchar_t* note = ui().status_note.empty() ? nullptr : ui().status_note.c_str();
    auto next = OptionsControls::format_status(gpu.c_str(), snap.fps_engine, note);
    if (ui().last_status_text != next) {
        ui().last_status_text = next;
        ui().controls.set_status_text(next.c_str());
    }
}

void request_enable_game_fps(HWND hwnd) {
    const int choice = MessageBoxW(
        hwnd,
        L"Game FPS requires one-time Administrator permission.\n\n"
        L"Clicking OK will request elevation once and add your Windows account to the built-in "
        L"\"Performance Log Users\" group.\n\n"
        L"Game FPS will start immediately, and no Admin prompts will be needed after your next Windows sign-in.",
        L"Enable Game FPS",
        MB_OKCANCEL | MB_ICONINFORMATION);
    if (choice == IDOK && relaunch_enable_game_fps()) {
        DestroyWindow(hwnd);
    }
}

void open_options_window(HWND hwnd) {
    if (ui().has_controls) {
        ui().controls.refresh_monitor_list(ui().cfg.monitor_target);
    }
    show_options_window(hwnd);
    auto [snap, gpu] = read_latest_metrics();
    refresh_status_if_visible(hwnd, snap, gpu);
}

void apply_and_persist(HWND hwnd, const AppConfig& cfg, const wchar_t* note) {
    sync_worker_atomics(cfg);
    cfg.save();
    ui().status_note.assign(note ? note : L"");

    auto [snap, gpu] = read_latest_metrics();
    if (ui().overlay) {
        ui().overlay->apply_config(cfg);
        ui().overlay->update(cfg, snap);
    }
    refresh_status_if_visible(hwnd, snap, gpu);
}

void nudge_position(HWND hwnd, int32_t dx, int32_t dy) {
    AppConfig cfg = ui().cfg;
    auto [base_x, base_y] = (cfg.anchor_corner == AnchorCorner::Custom || !ui().overlay)
        ? std::pair<int32_t, int32_t>{cfg.overlay_x, cfg.overlay_y}
        : ui().overlay->current_position();
    cfg.anchor_corner = AnchorCorner::Custom;
    cfg.overlay_x = base_x + dx;
    cfg.overlay_y = base_y + dy;
    cfg.sanitize();
    ui().cfg = cfg;
    if (ui().has_controls) {
        ui().controls.sync_position_fields(cfg.overlay_x, cfg.overlay_y, cfg.anchor_corner);
    }
    apply_and_persist(hwnd, cfg, L"Saved");
}

void nudge_zoom(HWND hwnd, int32_t delta_pct) {
    AppConfig cfg = ui().cfg;
    uint32_t next = static_cast<uint32_t>(std::clamp<int32_t>(
        static_cast<int32_t>(cfg.zoom_pct) + delta_pct,
        static_cast<int32_t>(ZOOM_MIN_PCT),
        static_cast<int32_t>(ZOOM_MAX_PCT)));
    if (next == cfg.zoom_pct) return;
    cfg.zoom_pct = next;
    cfg.sanitize();
    ui().cfg = cfg;
    if (ui().has_controls) ui().controls.sync_zoom_controls(cfg.zoom_pct);
    apply_and_persist(hwnd, cfg, L"Saved");
}

void nudge_bg_opacity(HWND hwnd, int32_t delta) {
    AppConfig cfg = ui().cfg;
    uint8_t next = static_cast<uint8_t>(std::clamp<int32_t>(
        static_cast<int32_t>(cfg.bg_opacity_pct) + delta, 0, 100));
    if (next == cfg.bg_opacity_pct) return;
    cfg.bg_opacity_pct = next;
    ui().cfg = cfg;
    if (ui().has_controls) ui().controls.sync_bg_opacity_controls(cfg.bg_opacity_pct);
    apply_and_persist(hwnd, cfg, L"Saved");
}

void apply_zoom_edit(HWND hwnd) {
    if (!ui().has_controls) return;
    AppConfig cfg = ui().cfg;
    if (auto z = ui().controls.read_zoom_edit()) {
        bool changed = (cfg.zoom_pct != *z);
        cfg.zoom_pct = *z;
        cfg.sanitize();
        ui().cfg = cfg;
        ui().controls.sync_zoom_controls(cfg.zoom_pct);
        if (changed) apply_and_persist(hwnd, cfg, L"Saved");
    } else {
        ui().controls.sync_zoom_text(cfg.zoom_pct);
    }
}

void apply_bg_opacity_edit(HWND hwnd) {
    if (!ui().has_controls) return;
    AppConfig cfg = ui().cfg;
    if (auto op = ui().controls.read_bg_opacity_edit()) {
        bool changed = (cfg.bg_opacity_pct != *op);
        cfg.bg_opacity_pct = *op;
        ui().cfg = cfg;
        ui().controls.sync_bg_opacity_controls(*op);
        if (changed) apply_and_persist(hwnd, cfg, L"Saved");
    } else {
        ui().controls.sync_bg_opacity_text(cfg.bg_opacity_pct);
    }
}

void apply_position_edits(HWND hwnd) {
    if (!ui().has_controls) return;
    auto [px, py] = ui().controls.read_position_edits();
    AppConfig cfg = ui().cfg;
    int32_t new_x = px.value_or(cfg.overlay_x);
    int32_t new_y = py.value_or(cfg.overlay_y);
    if (new_x != cfg.overlay_x || new_y != cfg.overlay_y) {
        cfg.anchor_corner = AnchorCorner::Custom;
        cfg.overlay_x = new_x;
        cfg.overlay_y = new_y;
        cfg.sanitize();
        ui().cfg = cfg;
        ui().controls.sync_position_fields(cfg.overlay_x, cfg.overlay_y, cfg.anchor_corner);
        apply_and_persist(hwnd, cfg, L"Saved");
    } else if (!px.has_value() || !py.has_value()) {
        ui().controls.sync_position_fields(cfg.overlay_x, cfg.overlay_y, cfg.anchor_corner);
    }
}

bool apply_edit_hwnd(HWND hwnd, HWND target, bool select_all) {
    if (!ui().has_controls || !target) return false;
    const auto& c = ui().controls;
    if (target == c.edt_zoom) {
        apply_zoom_edit(hwnd);
    } else if (target == c.edt_bg_opacity) {
        apply_bg_opacity_edit(hwnd);
    } else if (target == c.edt_pos_x || target == c.edt_pos_y) {
        apply_position_edits(hwnd);
    } else {
        return false;
    }
    if (select_all) select_all_edit_text(target);
    return true;
}

LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (ui().taskbar_created_msg != 0 && msg == ui().taskbar_created_msg) {
        if (ui().tray) ui().tray->add(APP_NAME_W);
        ui().last_tip_key.reset();
        return 0;
    }

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            if (ui().has_controls) {
                ui().controls.paint_window(hwnd);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            if (ui().has_controls) {
                return ui().controls.ctl_color(reinterpret_cast<HDC>(wparam), reinterpret_cast<HWND>(lparam));
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);

        case WM_METRICS_READY: {
            auto [snap, gpu] = read_latest_metrics();
            const AppConfig cfg = ui().cfg;
            if (ui().overlay) ui().overlay->update(cfg, snap);
            refresh_status_if_visible(hwnd, snap, gpu);

            TipKey tk;
            if (snap.fps.has_value()) tk.fps = static_cast<uint32_t>(std::max(0.0f, std::round(*snap.fps)));
            tk.cpu       = static_cast<uint32_t>(std::max(0.0f, std::round(snap.cpu_usage_pct)));
            tk.ram_used  = static_cast<uint32_t>(std::max(0.0f, std::round(snap.ram_used_gb)));
            tk.ram_total = static_cast<uint32_t>(std::max(0.0f, std::round(snap.ram_total_gb)));

            const uint64_t now_ms = GetTickCount64();
            const bool tip_due = !ui().last_tip_key.has_value() ||
                                 (now_ms - ui().last_tip_ms >= 2500ULL);
            if (tip_due && (!ui().last_tip_key.has_value() || *ui().last_tip_key != tk)) {
                ui().last_tip_key = tk;
                ui().last_tip_ms  = now_ms;
                wchar_t tip[128];
                if (tk.fps.has_value()) {
                    wsprintfW(tip, L"%s | %u FPS | CPU %u%%", APP_NAME_W, *tk.fps, tk.cpu);
                } else {
                    wsprintfW(tip, L"%s | CPU %u%% | RAM %u/%u GB",
                              APP_NAME_W, tk.cpu, tk.ram_used, tk.ram_total);
                }
                if (ui().tray) ui().tray->update_tooltip(tip);
            }
            return 0;
        }

        case WM_SHOW_EXISTING:
            open_options_window(hwnd);
            return 0;

        case WM_OVERLAY_MOVED: {
            AppConfig cfg = ui().cfg;
            cfg.overlay_x = static_cast<int32_t>(static_cast<intptr_t>(wparam));
            cfg.overlay_y = static_cast<int32_t>(lparam);
            cfg.anchor_corner = AnchorCorner::Custom;
            cfg.sanitize();
            ui().cfg = cfg;
            if (ui().has_controls) {
                ui().controls.sync_position_fields(cfg.overlay_x, cfg.overlay_y, cfg.anchor_corner);
            }
            cfg.save();
            return 0;
        }

        case WM_HOTKEY:
            if (static_cast<int>(wparam) == HOTKEY_TOGGLE_OV) {
                AppConfig cfg = ui().cfg;
                cfg.overlay_visible = !cfg.overlay_visible;
                ui().cfg = cfg;
                if (ui().has_controls) ui().controls.sync_from_config(cfg);
                apply_and_persist(hwnd, cfg, nullptr);
            }
            return 0;

        case WM_HSCROLL:
            if (ui().has_controls) {
                HWND src = reinterpret_cast<HWND>(lparam);
                if (src == ui().controls.trk_zoom) {
                    uint32_t zp = ui().controls.read_zoom_slider_pct();
                    if (ui().cfg.zoom_pct != zp) {
                        ui().cfg.zoom_pct = zp;
                        ui().controls.sync_zoom_text(zp);
                        apply_and_persist(hwnd, ui().cfg, L"Saved");
                    }
                } else if (src == ui().controls.trk_bg_opacity) {
                    uint8_t op = ui().controls.read_bg_opacity_slider();
                    if (ui().cfg.bg_opacity_pct != op) {
                        ui().cfg.bg_opacity_pct = op;
                        ui().controls.sync_bg_opacity_text(op);
                        apply_and_persist(hwnd, ui().cfg, L"Saved");
                    }
                }
            }
            return 0;

        case WM_TRAY_ICON: {
            UINT ev = static_cast<UINT>(lparam & 0xFFFFu);
            if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK) {
                open_options_window(hwnd);
            } else if (ev == WM_RBUTTONUP && ui().tray) {
                auto [snap, gpu] = read_latest_metrics();
                show_tray_context_menu(ui().tray->hwnd(), ui().cfg, snap.fps_engine == FpsEngine::PermissionRequired);
            }
            return 0;
        }

        case WM_COMMAND: {
            const WORD id     = LOWORD(wparam);
            const WORD notify = HIWORD(wparam);

            switch (id) {
                case CMD_TRAY_OPTIONS:
                    open_options_window(hwnd);
                    return 0;
                case CMD_TRAY_TOGGLE_OV: {
                    AppConfig cfg = ui().cfg;
                    cfg.overlay_visible = !cfg.overlay_visible;
                    ui().cfg = cfg;
                    if (ui().has_controls) ui().controls.sync_from_config(cfg);
                    apply_and_persist(hwnd, cfg, nullptr);
                    return 0;
                }
                case CMD_TRAY_TOGGLE_LOCK: {
                    AppConfig cfg = ui().cfg;
                    cfg.overlay_locked = !cfg.overlay_locked;
                    ui().cfg = cfg;
                    if (ui().has_controls) ui().controls.sync_from_config(cfg);
                    apply_and_persist(hwnd, cfg, nullptr);
                    return 0;
                }
                case CMD_TRAY_ENABLE_FPS:
                    request_enable_game_fps(hwnd);
                    return 0;
                case CMD_TRAY_EXIT:
                    DestroyWindow(hwnd);
                    return 0;
                default:
                    break;
            }

            if (is_syncing_controls()) return 0;

            switch (id) {
                case ID_CHK_FPS:
                case ID_CHK_FPS_1PCT_LOW:
                case ID_CHK_FRAMETIME:
                case ID_CHK_CPU_USAGE:
                case ID_CHK_CPU_TEMP:
                case ID_CHK_SYS_RAM:
                case ID_CHK_GPU_USAGE:
                case ID_CHK_GPU_VRAM:
                case ID_CHK_GPU_TEMP:
                case ID_CHK_OVERLAY_VIS:
                case ID_CHK_OVERLAY_UNLOCK:
                case ID_CHK_START_MIN:
                case ID_CHK_RUN_STARTUP:
                    if (notify == BN_CLICKED && ui().has_controls) {
                        AppConfig cfg = ui().cfg;
                        ui().controls.read_into_config(cfg);
                        ui().cfg = cfg;
                        apply_and_persist(hwnd, cfg, L"Saved");
                    }
                    break;

                case ID_CMB_MONITOR:
                    if (notify == CBN_SELCHANGE && ui().has_controls) {
                        AppConfig cfg = ui().cfg;
                        ui().controls.read_into_config(cfg);
                        if (cfg.anchor_corner == AnchorCorner::Custom) {
                            cfg.anchor_corner = AnchorCorner::TopLeft;
                        }
                        ui().cfg = cfg;
                        apply_and_persist(hwnd, cfg, L"Saved");
                        if (ui().overlay) {
                            auto [ox, oy] = ui().overlay->current_position();
                            cfg.overlay_x = ox;
                            cfg.overlay_y = oy;
                            ui().cfg = cfg;
                            ui().controls.sync_position_fields(ox, oy, cfg.anchor_corner);
                            cfg.save();
                        }
                    }
                    break;

                case ID_CMB_CORNER:
                    if (notify == CBN_SELCHANGE && ui().has_controls) {
                        AppConfig cfg = ui().cfg;
                        ui().controls.read_into_config(cfg);
                        ui().cfg = cfg;
                        apply_and_persist(hwnd, cfg, L"Saved");
                        if (cfg.anchor_corner != AnchorCorner::Custom && ui().overlay) {
                            auto [ox, oy] = ui().overlay->current_position();
                            cfg.overlay_x = ox;
                            cfg.overlay_y = oy;
                            ui().cfg = cfg;
                            ui().controls.sync_position_fields(ox, oy, cfg.anchor_corner);
                            cfg.save();
                        }
                    }
                    break;

                case ID_CMB_REFRESH:
                    if (notify == CBN_SELCHANGE && ui().has_controls) {
                        AppConfig cfg = ui().cfg;
                        ui().controls.read_into_config(cfg);
                        ui().cfg = cfg;
                        apply_and_persist(hwnd, cfg, L"Saved");
                    }
                    break;

                case ID_BTN_ZOOM_DEC:
                    if (notify == BN_CLICKED) nudge_zoom(hwnd, -static_cast<int32_t>(ZOOM_STEP_PCT));
                    break;
                case ID_BTN_ZOOM_INC:
                    if (notify == BN_CLICKED) nudge_zoom(hwnd, static_cast<int32_t>(ZOOM_STEP_PCT));
                    break;

                case ID_BTN_OPACITY_DEC:
                    if (notify == BN_CLICKED) nudge_bg_opacity(hwnd, -static_cast<int32_t>(BG_OPACITY_STEP));
                    break;
                case ID_BTN_OPACITY_INC:
                    if (notify == BN_CLICKED) nudge_bg_opacity(hwnd, static_cast<int32_t>(BG_OPACITY_STEP));
                    break;

                case ID_BTN_X_DEC:
                    if (notify == BN_CLICKED) nudge_position(hwnd, -POS_NUDGE_STEP, 0);
                    break;
                case ID_BTN_X_INC:
                    if (notify == BN_CLICKED) nudge_position(hwnd, POS_NUDGE_STEP, 0);
                    break;
                case ID_BTN_Y_DEC:
                    if (notify == BN_CLICKED) nudge_position(hwnd, 0, -POS_NUDGE_STEP);
                    break;
                case ID_BTN_Y_INC:
                    if (notify == BN_CLICKED) nudge_position(hwnd, 0, POS_NUDGE_STEP);
                    break;

                case ID_EDT_ZOOM:
                    if (notify == EN_KILLFOCUS) apply_zoom_edit(hwnd);
                    break;
                case ID_EDT_BG_OPACITY:
                    if (notify == EN_KILLFOCUS) apply_bg_opacity_edit(hwnd);
                    break;
                case ID_EDT_POS_X:
                case ID_EDT_POS_Y:
                    if (notify == EN_KILLFOCUS) apply_position_edits(hwnd);
                    break;

                case ID_BTN_TRAY:
                    if (notify == BN_CLICKED) hide_options_window(hwnd);
                    break;
                case ID_BTN_ENABLE_FPS:
                    if (notify == BN_CLICKED) request_enable_game_fps(hwnd);
                    break;
                case ID_BTN_EXIT:
                    if (notify == BN_CLICKED) DestroyWindow(hwnd);
                    break;

                default:
                    break;
            }
            return 0;
        }

        case WM_DISPLAYCHANGE: {
            if (ui().has_controls) {
                ui().controls.refresh_monitor_list(ui().cfg.monitor_target);
            }
            if (ui().overlay) {
                auto [snap, gpu] = read_latest_metrics();
                ui().overlay->update(ui().cfg, snap);
            }
            return 0;
        }

        case WM_SYSCOMMAND:
            if ((wparam & 0xFFF0u) == SC_MINIMIZE) {
                apply_edit_hwnd(hwnd, GetFocus(), false);
                hide_options_window(hwnd);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wparam, lparam);

        case WM_CLOSE:
            apply_edit_hwnd(hwnd, GetFocus(), false);
            hide_options_window(hwnd);
            return 0;

        case WM_DESTROY:
            UnregisterHotKey(hwnd, HOTKEY_TOGGLE_OV);
            ui().tray.reset();
            ui().overlay.reset();
            if (ui().has_controls) {
                ui().controls.destroy_resources();
                ui().has_controls = false;
            }
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
}

DWORD WINAPI telemetry_worker_proc(LPVOID param) {
    HWND hwnd = static_cast<HWND>(param);
    auto& w = ui().worker;

    SysMonitor sys_mon;
    GpuMonitor gpu_mon;
    FpsMonitor fps_mon;

    auto publish_gpu_name = [&]() {
        auto gname = utf8_to_wide(gpu_mon.gpu_name());
        AcquireSRWLockExclusive(&w.metrics_lock);
        w.gpu_name.assign(gname.c_str(), gname.size());
        w.metrics.fps_engine = fps_mon.engine();
        ReleaseSRWLockExclusive(&w.metrics_lock);
    };

    if (w.need_gpu.load(std::memory_order_relaxed)) {
        gpu_mon.ensure_initialized();
    }
    publish_gpu_name();
    PostMessageW(hwnd, WM_METRICS_READY, 0, 0);

    for (;;) {
        const bool overlay_active = w.overlay_active.load(std::memory_order_relaxed);
        const bool want_gpu_cfg   = w.need_gpu.load(std::memory_order_relaxed);
        const bool need_fps       = overlay_active && w.need_fps.load(std::memory_order_relaxed);
        const bool need_1pct_low  = need_fps && w.need_fps_1pct_low.load(std::memory_order_relaxed);
        const bool need_cpu_temp  = overlay_active && w.need_cpu_temp.load(std::memory_order_relaxed);
        const bool need_gpu       = overlay_active && want_gpu_cfg;

        if (want_gpu_cfg && !gpu_mon.is_initialized()) {
            gpu_mon.ensure_initialized();
            publish_gpu_name();
        } else if (!want_gpu_cfg && gpu_mon.is_initialized()) {
            gpu_mon.release();
            AcquireSRWLockExclusive(&w.metrics_lock);
            auto gname = utf8_to_wide(gpu_mon.gpu_name());
            w.gpu_name.assign(gname.c_str(), gname.size());
            w.metrics.gpu_usage_pct.reset();
            w.metrics.vram_used_gb.reset();
            w.metrics.vram_total_gb.reset();
            w.metrics.gpu_temp_c.reset();
            ReleaseSRWLockExclusive(&w.metrics_lock);
        }

        const bool need_hw_gpu_t = need_gpu && gpu_mon.needs_hwinfo_temp();
        const SysSample sys = sys_mon.sample(need_cpu_temp, need_hw_gpu_t);
        std::optional<GpuSample> gpu;
        if (need_gpu) gpu = gpu_mon.sample(sys.hwinfo_gpu_temp_c);

        FpsStats fps_stats;
        FpsEngine engine = fps_mon.engine();
        if (need_fps) {
            auto sampled = fps_mon.sample(need_1pct_low);
            fps_stats = sampled.first;
            engine    = sampled.second;
        } else {
            fps_mon.pause();
        }

        AcquireSRWLockExclusive(&w.metrics_lock);
        w.metrics.fps           = fps_stats.fps;
        w.metrics.fps_1pct_low  = fps_stats.fps_1pct_low;
        w.metrics.frame_time_ms = fps_stats.frame_time_ms;
        w.metrics.fps_engine    = engine;
        w.metrics.cpu_usage_pct = sys.cpu_usage_pct;
        w.metrics.cpu_temp_c    = sys.cpu_temp_c;
        w.metrics.ram_used_gb   = sys.ram_used_gb;
        w.metrics.ram_total_gb  = sys.ram_total_gb;
        if (gpu.has_value()) {
            w.metrics.gpu_usage_pct = gpu->gpu_usage_pct;
            w.metrics.vram_used_gb  = gpu->vram_used_gb;
            w.metrics.vram_total_gb = gpu->vram_total_gb;
            w.metrics.gpu_temp_c    = gpu->gpu_temp_c;
        }
        ReleaseSRWLockExclusive(&w.metrics_lock);

        PostMessageW(hwnd, WM_METRICS_READY, 0, 0);

        const uint32_t base_ms   = std::clamp(w.refresh_ms.load(std::memory_order_relaxed), 250u, 2000u);
        const DWORD    target_ms = overlay_active ? base_ms : std::max<uint32_t>(base_ms, 2000u);

        AcquireSRWLockExclusive(&w.wake_lock);
        if (!w.stop) {
            SleepConditionVariableSRW(&w.wake_cv, &w.wake_lock, target_ms, 0);
        }
        const bool should_stop = w.stop;
        ReleaseSRWLockExclusive(&w.wake_lock);
        if (should_stop) break;
    }

    fps_mon.shutdown();
    return 0;
}

} // namespace

void focus_existing_instance() {
    HWND existing = FindWindowW(MAIN_CLASS, nullptr);
    if (existing) {
        PostMessageW(existing, WM_SHOW_EXISTING, 0, 0);
    }
}

void run_app(bool start_minimized_arg, bool fps_perm_granted) {
    AppConfig cfg = AppConfig::load();
    ui().cfg = cfg;
    ui().worker.gpu_name.assign(L"Detecting...");
    if (fps_perm_granted) {
        ui().status_note.assign(L"Permission saved (no Admin prompt after next sign-in)");
    }

    HINSTANCE hinstance = GetModuleHandleW(nullptr);
    HICON icon_lg = load_app_icon(hinstance, 32);
    HICON icon_sm = load_app_icon(hinstance, 16);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = main_wnd_proc;
    wc.hInstance     = hinstance;
    wc.hIcon         = icon_lg;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = MAIN_CLASS;
    wc.hIconSm       = icon_sm;
    RegisterClassExW(&wc);

    RECT rc = compute_options_window_rect();
    HWND hwnd = CreateWindowExW(
        0, MAIN_CLASS, L"Just a FPS monitor - Options", options_window_style(),
        rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hinstance, nullptr);
    if (!hwnd) {
        UnregisterClassW(MAIN_CLASS, hinstance);
        if (icon_lg) DestroyIcon(icon_lg);
        if (icon_sm) DestroyIcon(icon_sm);
        return;
    }

    ui().taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");
    // Allow TaskbarCreated & single-instance focus even when elevated (UIPI).
    ChangeWindowMessageFilterEx(hwnd, ui().taskbar_created_msg, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd, WM_SHOW_EXISTING, MSGFLT_ALLOW, nullptr);
    RegisterHotKey(hwnd, HOTKEY_TOGGLE_OV, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_O_KEY);

    sync_worker_atomics(cfg);

    ui().controls     = OptionsControls::build(hwnd, hinstance, icon_lg, cfg);
    ui().has_controls = true;
    ui().overlay      = OverlayWindow::create(hinstance, hwnd, cfg);
    ui().tray         = HeapBox<TrayIcon>::make(hwnd, load_app_icon(hinstance, 32));

    if (!start_minimized_arg && !cfg.start_minimized) {
        open_options_window(hwnd);
    } else {
        hide_options_window(hwnd);
    }

    HANDLE worker_thread = CreateThread(
        nullptr,
        256 * 1024,
        telemetry_worker_proc,
        hwnd,
        STACK_SIZE_PARAM_IS_A_RESERVATION,
        nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
            apply_edit_hwnd(hwnd, msg.hwnd, true)) {
            continue;
        }
        if (IsDialogMessageW(hwnd, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    ui().worker.request_stop();
    if (worker_thread) {
        WaitForSingleObject(worker_thread, 4000);
        CloseHandle(worker_thread);
    }

    UnregisterClassW(MAIN_CLASS, hinstance);
    if (icon_lg) DestroyIcon(icon_lg);
    if (icon_sm) DestroyIcon(icon_sm);
}

} // namespace jfps
#endif
