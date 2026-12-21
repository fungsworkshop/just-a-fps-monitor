#include "hwinfo_shm.hpp"

#ifdef _WIN32
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace jfps {
namespace {

constexpr uint32_t HWINFO_SIGNATURE  = 0x53695748u; // "HWiS"
constexpr uint32_t READING_TYPE_TEMP = 1;

#pragma pack(push, 1)
struct HwInfoHeader {
    uint32_t signature;
    uint32_t version;
    uint32_t revision;
    int64_t  poll_time;
    uint32_t offset_sensor_section;
    uint32_t size_sensor_element;
    uint32_t num_sensor_elements;
    uint32_t offset_reading_section;
    uint32_t size_reading_element;
    uint32_t num_reading_elements;
};

struct HwInfoReading {
    uint32_t reading_type;
    uint32_t sensor_index;
    uint32_t reading_id;
    char     label_orig[128];
    char     label_user[128];
    char     unit[16];
    double   value;
    double   value_min;
    double   value_max;
    double   value_avg;
};
#pragma pack(pop)

inline char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
}

inline std::string_view cstr_view(const char* buf, size_t max_len) {
    size_t len = 0;
    while (len < max_len && buf[len] != '\0') ++len;
    return std::string_view(buf, len);
}

inline bool eq_ascii_ci(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) return false;
    }
    return true;
}

inline bool starts_with_ascii_ci(std::string_view h, std::string_view prefix) {
    return h.size() >= prefix.size() && eq_ascii_ci(std::string_view(h.data(), prefix.size()), prefix);
}

inline bool contains_ascii_ci(std::string_view h, std::string_view needle) {
    if (needle.empty() || h.size() < needle.size()) return false;
    const size_t limit = h.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        if (eq_ascii_ci(std::string_view(h.data() + i, needle.size()), needle)) return true;
    }
    return false;
}

std::optional<HwInfoTemps> parse_mapped_region(const void* base) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(base, &mbi, sizeof(mbi)) == 0) return std::nullopt;
    const size_t region_size = mbi.RegionSize;
    if (region_size < sizeof(HwInfoHeader)) return std::nullopt;

    HwInfoHeader hdr{};
    std::memcpy(&hdr, base, sizeof(hdr));
    if (hdr.signature != HWINFO_SIGNATURE) return std::nullopt;

    const size_t reading_offset = hdr.offset_reading_section;
    const size_t reading_size   = hdr.size_reading_element;
    const size_t reading_count  = hdr.num_reading_elements;
    if (reading_size < sizeof(HwInfoReading) || reading_count == 0) return std::nullopt;

    const size_t max_entries = std::min<size_t>(reading_count, 4096);
    const auto* bytes = static_cast<const uint8_t*>(base);

    HwInfoTemps temps;
    uint8_t cpu_prio = 0;
    uint8_t gpu_prio = 0;

    for (size_t i = 0; i < max_entries; ++i) {
        if (i > (region_size - reading_offset) / reading_size) break;
        const size_t off = reading_offset + i * reading_size;
        if (off > region_size || sizeof(HwInfoReading) > region_size - off) break;

        HwInfoReading entry{};
        std::memcpy(&entry, bytes + off, sizeof(entry));
        if (entry.reading_type != READING_TYPE_TEMP) continue;

        const float val = static_cast<float>(entry.value);
        if (val < 5.0f || val > 130.0f) continue;

        const std::string_view label = cstr_view(entry.label_orig, sizeof(entry.label_orig));

        if (cpu_prio < 4) {
            uint8_t p = 0;
            if (contains_ascii_ci(label, "cpu (tctl/tdie)") || contains_ascii_ci(label, "cpu package")) {
                p = 4;
            } else if (contains_ascii_ci(label, "cpu die") || contains_ascii_ci(label, "core max")) {
                p = 3;
            } else if (eq_ascii_ci(label, "cpu") || starts_with_ascii_ci(label, "cpu ") ||
                       contains_ascii_ci(label, "core temperatures")) {
                p = 2;
            } else if (contains_ascii_ci(label, "cpu") && !contains_ascii_ci(label, "fan") &&
                       !contains_ascii_ci(label, "vrm")) {
                p = 1;
            }
            if (p > cpu_prio) {
                cpu_prio = p;
                temps.cpu_temp_c = val;
            }
        }

        if (gpu_prio < 4) {
            uint8_t p = 0;
            if (eq_ascii_ci(label, "gpu temperature") || eq_ascii_ci(label, "gpu core")) {
                p = 4;
            } else if (contains_ascii_ci(label, "gpu temperature") &&
                       !contains_ascii_ci(label, "hot spot") && !contains_ascii_ci(label, "memory")) {
                p = 3;
            } else if (contains_ascii_ci(label, "gpu") && !contains_ascii_ci(label, "memory") &&
                       !contains_ascii_ci(label, "hot spot") && !contains_ascii_ci(label, "vrm")) {
                p = 2;
            }
            if (p > gpu_prio) {
                gpu_prio = p;
                temps.gpu_temp_c = val;
            }
        }

        if (cpu_prio == 4 && gpu_prio == 4) break;
    }

    if (temps.cpu_temp_c.has_value() || temps.gpu_temp_c.has_value()) {
        return temps;
    }
    return std::nullopt;
}

} // namespace

std::optional<HwInfoTemps> read_hwinfo_temps() {
    HANDLE hmap = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Global\\HWiNFO_SENS_SM2");
    if (!hmap) return std::nullopt;
    const void* view = MapViewOfFile(hmap, FILE_MAP_READ, 0, 0, 0);
    if (!view) {
        CloseHandle(hmap);
        return std::nullopt;
    }
    auto res = parse_mapped_region(view);
    UnmapViewOfFile(view);
    CloseHandle(hmap);
    return res;
}

} // namespace jfps
#endif
