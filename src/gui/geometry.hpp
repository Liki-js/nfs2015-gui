#pragma once

#include <algorithm>
#include <cmath>

namespace nfs::gui {

struct SliderRail {
    float first{}, last{};

    [[nodiscard]] float at(double fraction) const {
        return std::lerp(first, last, static_cast<float>(std::clamp(fraction, 0.0, 1.0)));
    }
    [[nodiscard]] double fraction_at(float position) const {
        return first < last ? std::clamp((static_cast<double>(position) - first) / (last - first), 0.0, 1.0) : 0.0;
    }
};

inline SliderRail slider_rail(float left, float right, float grab_width) {
    // ImGui 1.92.9b SliderBehavior uses a fixed two-pixel inner pad for both double adapters.
    constexpr float imgui_grab_padding = 2.0f;
    const float inset = std::min((right - left) * 0.5f, imgui_grab_padding + grab_width * 0.5f);
    return {left + inset, right - inset};
}

inline double slider_fraction(double value, double min, double max) {
    if (!std::isfinite(value) || !std::isfinite(min) || !std::isfinite(max) || max <= min) return 0.0;
    return std::clamp((value - min) / (max - min), 0.0, 1.0);
}

inline float effective_scale(float dpi, float preference, float width, float height) {
    constexpr float min_layout_width = 469.0f, min_layout_height = 245.0f;
    return std::max(0.25f, std::min({dpi * preference, width / min_layout_width, height / min_layout_height}));
}

} // namespace nfs::gui
