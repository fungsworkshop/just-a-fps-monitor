#pragma once

#include "config.hpp"
#include "small_util.hpp"

#include <cstdint>
#include <optional>

namespace jfps {

enum class FpsEngine : uint8_t {
    Etw,
    PermissionRequired,
    Idle,
};

inline const wchar_t* fps_engine_description(FpsEngine e) {
    switch (e) {
        case FpsEngine::Etw:                return L"Active (DirectX / Vulkan)";
        case FpsEngine::PermissionRequired: return L"Game FPS requires one-time Admin permission.";
        case FpsEngine::Idle:               return L"Initializing...";
    }
    return L"Initializing...";
}

/// Zero-allocation trivially copyable telemetry snapshot.
struct MetricsSnapshot {
    std::optional<float> fps;
    std::optional<float> fps_1pct_low;
    std::optional<float> frame_time_ms;
    FpsEngine            fps_engine = FpsEngine::Idle;

    float                cpu_usage_pct = 0.0f;
    std::optional<float> cpu_temp_c;

    float ram_used_gb  = 0.0f;
    float ram_total_gb = 0.0f;

    std::optional<float> gpu_usage_pct;
    std::optional<float> vram_used_gb;
    std::optional<float> vram_total_gb;
    std::optional<float> gpu_temp_c;
};

struct Rgb {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    bool operator==(const Rgb& o) const = default;
};

struct MetricSpan {
    SmallStr<24> text;
    Rgb          color;
};

struct StatRow {
    const char* label = "";
    Rgb         label_color;
    MetricSpan  spans[2]{};
    size_t      span_count = 0;

    void add_span(const char* s, Rgb c) {
        if (span_count < 2) {
            spans[span_count].text.assign(s);
            spans[span_count].color = c;
            ++span_count;
        }
    }
};

struct FpsHeader {
    SmallStr<16> value;
    Rgb          value_color;
    Rgb          tag_color;
};

struct OverlayLayout {
    std::optional<FpsHeader> fps;
    MetricSpan               fps_sub[3]{};
    size_t                   fps_sub_count = 0;
    StatRow                  rows[4]{};
    size_t                   row_count = 0;

    void add_fps_sub(const char* s, Rgb c) {
        if (fps_sub_count < 3) {
            fps_sub[fps_sub_count].text.assign(s);
            fps_sub[fps_sub_count].color = c;
            ++fps_sub_count;
        }
    }

    void add_row(const StatRow& r) {
        if (row_count < 4) {
            rows[row_count++] = r;
        }
    }
};

/// Zero-allocation stack fingerprint of visible rounded HUD values for early dirty-checking.
struct HudKey {
    uint16_t                show_mask = 0;
    std::optional<uint32_t> fps;
    std::optional<uint32_t> fps_1pct_low;
    std::optional<uint32_t> frame_time_tenths;
    uint32_t                cpu_pct = 0;
    std::optional<int32_t>  cpu_temp;
    uint32_t                ram_used = 0;
    uint32_t                ram_total = 0;
    std::optional<uint32_t> gpu_pct;
    std::optional<uint32_t> vram_used;
    std::optional<uint32_t> vram_total;
    std::optional<int32_t>  gpu_temp;

    bool operator==(const HudKey& o) const = default;

    static HudKey from_snapshot(const AppConfig& cfg, const MetricsSnapshot& m);
};

/// Build the tidy HUD layout with 2x hero FPS and rounded, column-aligned hardware rows.
OverlayLayout build_overlay_layout(const AppConfig& cfg, const HudKey& key);
OverlayLayout build_overlay_layout(const AppConfig& cfg, const MetricsSnapshot& m);

} // namespace jfps
