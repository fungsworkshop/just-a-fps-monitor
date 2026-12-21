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
    assert(cfg.show_cpu_usage);
    assert(cfg.show_cpu_temp);
    assert(cfg.show_sys_ram);
    assert(cfg.show_gpu_usage);
    assert(cfg.show_gpu_vram);
    assert(cfg.show_gpu_temp);
    assert(cfg.zoom_pct == 100);
    assert(cfg.bg_opacity_pct == 75);
    assert(cfg.any_metric_enabled());
}

static void test_sanitize_clamps_values() {
    AppConfig cfg;
    cfg.refresh_ms     = 50;
    cfg.zoom_pct       = 9999;
    cfg.bg_opacity_pct = 250;
    cfg.sanitize();
    assert(cfg.refresh_ms == 250);
    assert(cfg.zoom_pct == ZOOM_MAX_PCT);
    assert(cfg.bg_opacity_pct == 100);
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
    assert(layout.rows.size() == 4);
    assert(std::string(layout.rows[0].label) == "CPU");
    assert(layout.rows[0].spans[0].text == " 38%");
    assert(layout.rows[0].spans[1].text == "  68\xC2\xB0" "C");
    assert(std::string(layout.rows[1].label) == "RAM");
    assert(layout.rows[1].spans[0].text == "14 / 32 GB");
    assert(std::string(layout.rows[2].label) == "GPU");
    assert(layout.rows[2].spans[0].text == " 92%");
    assert(layout.rows[2].spans[1].text == "  77\xC2\xB0" "C");
    assert(std::string(layout.rows[3].label) == "VRAM");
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
    assert(layout.rows.size() == 3);
    assert(layout.rows[0].spans.size() == 1);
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

int main() {
    test_default_config();
    test_sanitize_clamps_values();
    test_zoom_parse_and_format();
    test_fps_exact_120();
    test_fps_ignores_duplicate_burst();
    test_fps_evicts_stale();
    test_fps_ring_wraparound();
    test_layout_rounded_and_2digit_vram();
    test_layout_high_capacity_ram_and_vram();
    test_hides_disabled_metrics();
    std::printf("All 10 C++ unit tests passed!\n");
    return 0;
}
