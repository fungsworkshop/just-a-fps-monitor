#include "metrics.hpp"

#include <algorithm>
#include <cmath>

namespace jfps {

namespace {

constexpr Rgb COL_FPS       {102, 255, 136};
constexpr Rgb COL_FPS_LOW   {255, 196,  77};
constexpr Rgb COL_FPS_CRIT  {255,  92,  92};
constexpr Rgb COL_CPU       { 94, 209, 255};
constexpr Rgb COL_RAM       {186, 148, 255};
constexpr Rgb COL_GPU       {130, 232, 118};
constexpr Rgb COL_VAL       {238, 242, 247};
constexpr Rgb COL_DIM       {150, 160, 174};
constexpr Rgb COL_TEMP_WARM {255, 196,  77};
constexpr Rgb COL_TEMP_HOT  {255,  88,  88};

Rgb temp_color(std::optional<int32_t> temp_c) {
    if (!temp_c.has_value()) return COL_DIM;
    if (*temp_c >= 85) return COL_TEMP_HOT;
    if (*temp_c >= 75) return COL_TEMP_WARM;
    return COL_VAL;
}

Rgb fps_value_color(std::optional<uint32_t> fps) {
    if (!fps.has_value()) return COL_DIM;
    if (*fps < 30) return COL_FPS_CRIT;
    if (*fps < 55) return COL_FPS_LOW;
    return COL_FPS;
}

uint32_t round_u32(float v) {
    if (!std::isfinite(v) || v <= 0.0f) return 0;
    return static_cast<uint32_t>(std::lround(v));
}

/// Tiny zero-CRT integer formatter avoiding libmingwex's ~20 KB printf implementation.
template <size_t N>
void append_u32_padded(SmallStr<N>& dst, uint32_t v, size_t min_width = 0) {
    char digits[12];
    size_t nd = 0;
    do {
        digits[nd++] = static_cast<char>('0' + (v % 10u));
        v /= 10u;
    } while (v > 0);
    for (size_t pad = nd; pad < min_width; ++pad) {
        dst.append(" ", 1);
    }
    while (nd > 0) {
        dst.append(&digits[--nd], 1);
    }
}

template <size_t N>
void append_i32_padded(SmallStr<N>& dst, int32_t v, size_t min_width = 0) {
    char tmp[16];
    size_t len = 0;
    uint32_t mag = 0;
    bool neg = (v < 0);
    if (neg) {
        mag = static_cast<uint32_t>(-(static_cast<int64_t>(v)));
    } else {
        mag = static_cast<uint32_t>(v);
    }
    char digits[12];
    size_t nd = 0;
    do {
        digits[nd++] = static_cast<char>('0' + (mag % 10u));
        mag /= 10u;
    } while (mag > 0);
    if (neg) tmp[len++] = '-';
    while (nd > 0) tmp[len++] = digits[--nd];
    for (size_t pad = len; pad < min_width; ++pad) {
        dst.append(" ", 1);
    }
    dst.append(tmp, len);
}

template <size_t N>
void append_str_padded(SmallStr<N>& dst, const char* s, size_t min_width) {
    size_t slen = std::strlen(s);
    for (size_t pad = slen; pad < min_width; ++pad) {
        dst.append(" ", 1);
    }
    dst.append(s, slen);
}

} // namespace

HudKey HudKey::from_snapshot(const AppConfig& cfg, const MetricsSnapshot& m) {
    HudKey k;
    k.show_mask = static_cast<uint16_t>(
        (cfg.show_fps ? 1u : 0u) |
        ((cfg.show_cpu_usage ? 1u : 0u) << 1) |
        ((cfg.show_cpu_temp ? 1u : 0u) << 2) |
        ((cfg.show_sys_ram ? 1u : 0u) << 3) |
        ((cfg.show_gpu_usage ? 1u : 0u) << 4) |
        ((cfg.show_gpu_vram ? 1u : 0u) << 5) |
        ((cfg.show_gpu_temp ? 1u : 0u) << 6) |
        ((cfg.show_fps_1pct_low ? 1u : 0u) << 7) |
        ((cfg.show_frametime ? 1u : 0u) << 8));

    if (cfg.show_fps && m.fps.has_value() && *m.fps > 0.0f) {
        k.fps = round_u32(*m.fps);
    }
    if (cfg.show_fps_1pct_low && m.fps_1pct_low.has_value() && *m.fps_1pct_low > 0.0f) {
        k.fps_1pct_low = round_u32(*m.fps_1pct_low);
    }
    if (cfg.show_frametime && m.frame_time_ms.has_value() && std::isfinite(*m.frame_time_ms) && *m.frame_time_ms > 0.0f) {
        k.frame_time_tenths = round_u32(*m.frame_time_ms * 10.0f);
    } else if (cfg.show_frametime && m.fps.has_value() && *m.fps > 0.0f) {
        k.frame_time_tenths = round_u32((1000.0f / *m.fps) * 10.0f);
    }
    if (cfg.show_cpu_usage) {
        k.cpu_pct = round_u32(std::clamp(m.cpu_usage_pct, 0.0f, 100.0f));
    }
    if (cfg.show_cpu_temp && m.cpu_temp_c.has_value()) {
        k.cpu_temp = static_cast<int32_t>(std::lround(*m.cpu_temp_c));
    }
    if (cfg.show_sys_ram && m.ram_total_gb > 0.0f) {
        k.ram_used  = round_u32(m.ram_used_gb);
        k.ram_total = round_u32(m.ram_total_gb);
    }
    if (cfg.show_gpu_usage && m.gpu_usage_pct.has_value()) {
        k.gpu_pct = round_u32(std::clamp(*m.gpu_usage_pct, 0.0f, 100.0f));
    }
    if (cfg.show_gpu_vram && m.vram_total_gb.has_value() && *m.vram_total_gb > 0.0f) {
        k.vram_total = round_u32(*m.vram_total_gb);
        if (m.vram_used_gb.has_value()) {
            k.vram_used = round_u32(*m.vram_used_gb);
        }
    }
    if (cfg.show_gpu_temp && m.gpu_temp_c.has_value()) {
        k.gpu_temp = static_cast<int32_t>(std::lround(*m.gpu_temp_c));
    }
    return k;
}

OverlayLayout build_overlay_layout(const AppConfig& cfg, const MetricsSnapshot& m) {
    return build_overlay_layout(cfg, HudKey::from_snapshot(cfg, m));
}

OverlayLayout build_overlay_layout(const AppConfig& cfg, const HudKey& key) {
    OverlayLayout out;

    if (cfg.show_fps) {
        FpsHeader h;
        if (key.fps.has_value()) {
            append_u32_padded(h.value, *key.fps);
        } else {
            h.value.assign("--");
        }
        h.value_color = fps_value_color(key.fps);
        h.tag_color   = COL_FPS;
        out.fps       = h;
    }

    if (cfg.show_fps_1pct_low || cfg.show_frametime) {
        if (cfg.show_fps_1pct_low) {
            out.add_fps_sub("1% ", COL_DIM);
            if (key.fps_1pct_low.has_value()) {
                SmallStr<24> s;
                append_u32_padded(s, *key.fps_1pct_low);
                out.add_fps_sub(s.c_str(), fps_value_color(key.fps_1pct_low));
            } else {
                out.add_fps_sub("--", COL_DIM);
            }
        }
        if (cfg.show_frametime) {
            SmallStr<24> s;
            if (cfg.show_fps_1pct_low) s.append("  ");
            if (key.frame_time_tenths.has_value()) {
                append_u32_padded(s, *key.frame_time_tenths / 10u);
                s.append(".");
                append_u32_padded(s, *key.frame_time_tenths % 10u);
                s.append(" ms");
                out.add_fps_sub(s.c_str(), COL_VAL);
            } else {
                s.append("-- ms");
                out.add_fps_sub(s.c_str(), COL_DIM);
            }
        }
    }

    if (cfg.show_cpu_usage || cfg.show_cpu_temp) {
        StatRow row;
        row.label = "CPU";
        row.label_color = COL_CPU;
        if (cfg.show_cpu_usage) {
            SmallStr<24> s;
            append_u32_padded(s, key.cpu_pct, 3);
            s.append("%");
            row.add_span(s.c_str(), COL_VAL);
        }
        if (cfg.show_cpu_temp) {
            SmallStr<24> s;
            if (cfg.show_cpu_usage) s.append("  ");
            if (key.cpu_temp.has_value()) {
                append_i32_padded(s, *key.cpu_temp, 2);
                s.append("\xC2\xB0" "C");
            } else {
                s.append("N/A");
            }
            row.add_span(s.c_str(), temp_color(key.cpu_temp));
        }
        out.add_row(row);
    }

    const size_t ram_w  = (key.ram_total >= 100) ? 3u : 2u;
    const size_t vram_w = (key.vram_total.has_value() && *key.vram_total >= 100) ? 3u : 2u;
    const size_t mem_w  = std::max(ram_w, vram_w);

    if (cfg.show_sys_ram) {
        StatRow row;
        row.label = "RAM";
        row.label_color = COL_RAM;
        if (key.ram_total > 0) {
            SmallStr<24> s;
            append_u32_padded(s, key.ram_used, mem_w);
            s.append(" / ");
            append_u32_padded(s, key.ram_total, mem_w);
            s.append(" GB");
            row.add_span(s.c_str(), COL_VAL);
        } else {
            row.add_span("N/A", COL_DIM);
        }
        out.add_row(row);
    }

    if (cfg.show_gpu_usage || cfg.show_gpu_temp) {
        StatRow row;
        row.label = "GPU";
        row.label_color = COL_GPU;
        if (cfg.show_gpu_usage) {
            if (key.gpu_pct.has_value()) {
                SmallStr<24> s;
                append_u32_padded(s, *key.gpu_pct, 3);
                s.append("%");
                row.add_span(s.c_str(), COL_VAL);
            } else {
                row.add_span("N/A", COL_DIM);
            }
        }
        if (cfg.show_gpu_temp) {
            SmallStr<24> s;
            if (cfg.show_gpu_usage) s.append("  ");
            if (key.gpu_temp.has_value()) {
                append_i32_padded(s, *key.gpu_temp, 2);
                s.append("\xC2\xB0" "C");
            } else {
                s.append("N/A");
            }
            row.add_span(s.c_str(), temp_color(key.gpu_temp));
        }
        out.add_row(row);
    }

    if (cfg.show_gpu_vram) {
        StatRow row;
        row.label = "VRAM";
        row.label_color = COL_GPU;
        if (key.vram_total.has_value()) {
            SmallStr<24> s;
            if (key.vram_used.has_value()) {
                append_u32_padded(s, *key.vram_used, mem_w);
                s.append(" / ");
                append_u32_padded(s, *key.vram_total, mem_w);
                s.append(" GB");
                row.add_span(s.c_str(), COL_VAL);
            } else {
                append_str_padded(s, "--", mem_w);
                s.append(" / ");
                append_u32_padded(s, *key.vram_total, mem_w);
                s.append(" GB");
                row.add_span(s.c_str(), COL_DIM);
            }
        } else {
            row.add_span("N/A", COL_DIM);
        }
        out.add_row(row);
    }

    return out;
}

} // namespace jfps
