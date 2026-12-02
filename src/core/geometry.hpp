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

struct Extent {
    float width{}, height{};
    [[nodiscard]] bool operator==(const Extent&) const = default;
};

struct Point {
    float x{}, y{};
    [[nodiscard]] bool operator==(const Point&) const = default;
};

struct OutputRect {
    Point origin;
    Extent size;
    [[nodiscard]] bool operator==(const OutputRect&) const = default;
};

inline constexpr float panel_width = 646.0f, panel_height = 614.0f, panel_margin = 14.0f;
inline constexpr float minimum_adaptive_scale = 0.64f;

[[nodiscard]] inline bool usable_layout(Extent size) {
    return std::isfinite(size.width) && std::isfinite(size.height) &&
        size.width >= 469.0f * minimum_adaptive_scale && size.height >= 245.0f * minimum_adaptive_scale;
}

[[nodiscard]] inline float adaptive_scale(Extent size, float preference) {
    if (!usable_layout(size) || !std::isfinite(preference) || preference <= 0.0f) return 0.0f;
    const float automatic = std::clamp(size.height / 1080.0f, 0.80f, 8.0f / 3.0f);
    const float fit = std::min(size.width / (panel_width + 2.0f * panel_margin),
                               0.90f * size.height / panel_height);
    return std::min(automatic * preference, std::max(minimum_adaptive_scale, fit));
}

// The platform supplies where the entire buffer is presented in client coordinates.
// The layout keeps the destination aspect ratio; DX11 projects it into the buffer.
struct OutputGeometry {
    Extent buffer;
    OutputRect output;
    [[nodiscard]] bool operator==(const OutputGeometry&) const = default;

    [[nodiscard]] Extent layout() const {
        return {buffer.height * output.size.width / output.size.height, buffer.height};
    }

    [[nodiscard]] Point framebuffer_scale() const {
        return {buffer.width / layout().width, 1.0f};
    }

    [[nodiscard]] Point to_layout(Point client) const {
        const float scale = buffer.height / output.size.height;
        return {(client.x - output.origin.x) * scale, (client.y - output.origin.y) * scale};
    }

    [[nodiscard]] bool contains(Point client) const {
        return client.x >= output.origin.x && client.y >= output.origin.y &&
            client.x < output.origin.x + output.size.width && client.y < output.origin.y + output.size.height;
    }
};

} // namespace nfs::gui
