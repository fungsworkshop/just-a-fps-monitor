#pragma once

#ifdef _WIN32
#include <optional>

namespace jfps {

struct HwInfoTemps {
    std::optional<float> cpu_temp_c;
    std::optional<float> gpu_temp_c;
};

/// Read CPU and GPU temperature from HWiNFO64 shared memory (`Global\HWiNFO_SENS_SM2`), zero heap allocations.
std::optional<HwInfoTemps> read_hwinfo_temps();

} // namespace jfps
#endif
