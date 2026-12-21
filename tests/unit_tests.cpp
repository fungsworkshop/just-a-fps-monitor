#include "../src/config.hpp"
#include "../src/fps_monitor.hpp"
#include "../src/metrics.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>

using namespace jfps;

static void test_default_config() {
    AppConfig cfg;
    assert(cfg.show_fps);
    assert(!cfg.show_fps_1pct_low);
    assert(!cfg.show_frametime);
    assert(cfg.show_cpu_usage);
    assert(cfg.show_cpu_temp);
    assert(cfg.show_sys_ram);
    assert(cfg.show_gpu_usage);
    assert(cfg.show_gpu_vram);
    assert(cfg.show_gpu_temp);
    assert(cfg.zoom_pct == 100);
    assert(cfg.bg_opacity_pct == 75);
    assert(cfg.monitor_target == MONITOR_PRIMARY);
    assert(cfg.any_fps_metric_enabled());
    assert(cfg.any_metric_enabled());
}

static void test_sanitize_clamps_values() {
    AppConfig cfg;
    cfg.refresh_ms     = 50;
    cfg.zoom_pct       = 9999;
    cfg.bg_opacity_pct = 250;
    cfg.monitor_target = 99;
    cfg.sanitize();
    assert(cfg.refresh_ms == 250);
    assert(cfg.zoom_pct == ZOOM_MAX_PCT);
    assert(cfg.bg_opacity_pct == 100);
    assert(cfg.monitor_target == MONITOR_MAX_INDEX);

    cfg.monitor_target = -99;
    cfg.sanitize();
    assert(cfg.monitor_target == MONITOR_ACTIVE_GAME);
}

static void test_zoom_parse_and_format() {
    AppConfig cfg;
    cfg.zoom_pct = 154;
    cfg.sanitize();
    assert(cfg.zoom_pct == 150);
    assert(format_zoom_value(cfg.zoom_pct) == "1.5");

    cfg.zoom_pct = 50;
    cfg.sanitize();
    assert(cfg.zoom_pct == 100);
    assert(format_zoom_value(cfg.zoom_pct) == "1.0");

    assert(parse_zoom_input("1.5") == 150u);
    assert(parse_zoom_input("2.3x") == 230u);
    assert(parse_zoom_input("1.56X") == 160u);
    assert(parse_zoom_input("9.0") == 400u);
    assert(parse_zoom_input("0.4") == 100u);
    assert(!parse_zoom_input("abc").has_value());
    assert(!parse_zoom_input("-1.0").has_value());
}

static void test_fps_exact_120() {
    FpsCalculator calc;
    const uint64_t step_ns = 1000000000ULL / 120ULL;
    for (uint64_t i = 0; i <= 120; ++i) {
        calc.record_frame(10000000000ULL + i * step_ns);
    }
    auto fps = calc.compute(11500000000ULL);
    assert(fps.has_value());
    assert(std::fabs(*fps - 120.0f) < 0.5f);
}

static void test_fps_ignores_duplicate_burst() {
    FpsCalculator calc;
    const uint64_t step_ns = 1000000000ULL / 60ULL;
    for (uint64_t i = 0; i <= 60; ++i) {
        uint64_t t = 5000000000ULL + i * step_ns;
        calc.record_frame(t);
        calc.record_frame(t + 50000ULL);
    }
    auto fps = calc.compute(6100000000ULL);
    assert(fps.has_value());
    assert(std::fabs(*fps - 60.0f) < 0.5f);
}

static void test_fps_evicts_stale() {
    FpsCalculator calc;
    calc.record_frame(1000000000ULL);
    calc.record_frame(1500000000ULL);
    assert(!calc.compute(5000000000ULL).has_value());
}

static void test_layout_rounded_and_2digit_vram() {
    AppConfig cfg;
    MetricsSnapshot snap;
    snap.fps           = 143.7f;
    snap.fps_engine    = FpsEngine::Etw;
    snap.cpu_usage_pct = 37.6f;
    snap.cpu_temp_c    = 67.8f;
    snap.ram_used_gb   = 14.4f;
    snap.ram_total_gb  = 31.9f;
    snap.gpu_usage_pct = 91.6f;
    snap.vram_used_gb  = 14.2f;
    snap.vram_total_gb = 32.0f;
    snap.gpu_temp_c    = 77.2f;

    auto layout = build_overlay_layout(cfg, snap);
    assert(layout.fps.has_value());
    assert(layout.fps->value == "144");
    assert(layout.fps_sub_count == 0);
    assert(layout.row_count == 4);
    assert(std::strcmp(layout.rows[0].label, "CPU") == 0);
    assert(layout.rows[0].spans[0].text == " 38%");
    assert(layout.rows[0].spans[1].text == "  68\xC2\xB0" "C");
    assert(std::strcmp(layout.rows[1].label, "RAM") == 0);
    assert(layout.rows[1].spans[0].text == "14 / 32 GB");
    assert(std::strcmp(layout.rows[2].label, "GPU") == 0);
    assert(layout.rows[2].spans[0].text == " 92%");
    assert(layout.rows[2].spans[1].text == "  77\xC2\xB0" "C");
    assert(std::strcmp(layout.rows[3].label, "VRAM") == 0);
    assert(layout.rows[3].spans[0].text == "14 / 32 GB");
}

static void test_layout_high_capacity_ram_and_vram() {
    AppConfig cfg;
    MetricsSnapshot snap;
    snap.ram_used_gb   = 24.0f;
    snap.ram_total_gb  = 128.0f;
    snap.vram_used_gb  = 14.0f;
    snap.vram_total_gb = 32.0f;

    auto layout = build_overlay_layout(cfg, snap);
    assert(layout.rows[1].spans[0].text == " 24 / 128 GB");
    assert(layout.rows[3].spans[0].text == " 14 /  32 GB");
}

static void test_hides_disabled_metrics() {
    AppConfig cfg;
    cfg.show_fps      = false;
    cfg.show_cpu_temp = false;
    cfg.show_gpu_vram = false;
    auto layout = build_overlay_layout(cfg, MetricsSnapshot{});
    assert(!layout.fps.has_value());
    assert(!cfg.any_fps_metric_enabled());
    assert(layout.row_count == 3);
    assert(layout.rows[0].span_count == 1);
}

static void test_fps_ring_wraparound() {
    FpsCalculator calc;
    const uint64_t step_ns = 1000000000ULL / 240ULL;
    const uint64_t start_ns = 10000000000ULL;
    for (uint64_t i = 0; i < FpsCalculator::MAX_STORED_FRAMES + 400; ++i) {
        calc.record_frame(start_ns + i * step_ns);
    }
    const uint64_t last_ns = start_ns + (FpsCalculator::MAX_STORED_FRAMES + 399) * step_ns;
    auto fps = calc.compute(last_ns + 1000000ULL);
    assert(fps.has_value());
    assert(std::fabs(*fps - 240.0f) < 1.0f);
}

static void test_fps_1pct_low_and_frametime() {
    FpsCalculator calc;
    uint64_t ts = 10000000000ULL;
    calc.record_frame(ts);
    // 100 intervals: 99 steady 10 ms frames + 1 stutter 50 ms frame (worst 1% = 20 FPS).
    for (int i = 0; i < 100; ++i) {
        ts += (i == 50) ? 50000000ULL : 10000000ULL;
        calc.record_frame(ts);
    }
    FpsStats st = calc.compute_stats(ts + 1000000ULL, true);
    assert(st.fps.has_value());
    assert(st.fps_1pct_low.has_value());
    assert(st.frame_time_ms.has_value());
    assert(std::fabs(*st.fps_1pct_low - 20.0f) < 0.5f);
    assert(*st.fps > 90.0f && *st.fps < 100.0f);
    assert(std::fabs(*st.frame_time_ms - (1000.0f / *st.fps)) < 0.05f);

    // When include_1pct_low is false, fps_1pct_low is skipped while frame_time_ms is still computed.
    FpsStats st_fast = calc.compute_stats(ts + 1000000ULL, false);
    assert(st_fast.fps.has_value());
    assert(!st_fast.fps_1pct_low.has_value());
    assert(st_fast.frame_time_ms.has_value());
}

static void test_layout_fps_sub_row() {
    AppConfig cfg;
    cfg.show_fps          = true;
    cfg.show_fps_1pct_low = true;
    cfg.show_frametime    = true;
    assert(cfg.any_fps_metric_enabled());

    MetricsSnapshot snap;
    snap.fps           = 120.0f;
    snap.fps_1pct_low  = 84.6f;
    snap.frame_time_ms = 8.33f;

    auto layout = build_overlay_layout(cfg, snap);
    assert(layout.fps.has_value());
    assert(layout.fps_sub_count == 3);
    assert(layout.fps_sub[0].text == "1% ");
    assert(layout.fps_sub[1].text == "85");
    assert(layout.fps_sub[2].text == "  8.3 ms");

    // Frame Time only, with main FPS disabled
    cfg.show_fps          = false;
    cfg.show_fps_1pct_low = false;
    cfg.show_frametime    = true;
    assert(cfg.any_fps_metric_enabled());
    auto ft_only = build_overlay_layout(cfg, snap);
    assert(!ft_only.fps.has_value());
    assert(ft_only.fps_sub_count == 1);
    assert(ft_only.fps_sub[0].text == "8.3 ms");

    // Missing data placeholders
    cfg.show_fps_1pct_low = true;
    auto empty_sub = build_overlay_layout(cfg, MetricsSnapshot{});
    assert(empty_sub.fps_sub_count == 3);
    assert(empty_sub.fps_sub[1].text == "--");
    assert(empty_sub.fps_sub[2].text == "  -- ms");
}

int main() {
    test_default_config();
    test_sanitize_clamps_values();
    test_zoom_parse_and_format();
    test_fps_exact_120();
    test_fps_ignores_duplicate_burst();
    test_fps_evicts_stale();
    test_fps_ring_wraparound();
    test_fps_1pct_low_and_frametime();
    test_layout_rounded_and_2digit_vram();
    test_layout_high_capacity_ram_and_vram();
    test_layout_fps_sub_row();
    test_hides_disabled_metrics();
    std::printf("All 12 C++ unit tests passed!\n");
    return 0;
}
