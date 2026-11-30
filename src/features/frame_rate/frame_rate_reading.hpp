#pragma once

#include <variant>

namespace nfs::features {

enum class FrameRateStatus { waiting, unavailable, stale, error };

struct AvailableFrameRate {
    double fps;
};

// Only an available reading carries a numeric value.
using FrameRateReading = std::variant<FrameRateStatus, AvailableFrameRate>;

} // namespace nfs::features
