#include "core/color.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace nfs {
namespace {

unsigned byte(float value) {
    return static_cast<unsigned>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

} // namespace

Rgba rgb8(unsigned red, unsigned green, unsigned blue, unsigned alpha) {
    constexpr float scale = 1.0f / 255.0f;
    return {red * scale, green * scale, blue * scale, alpha * scale};
}

Rgba hsv(float hue, float saturation, float value, float alpha) {
    const auto channel = [&](float shift) {
        const float turn = hue + shift;
        const float ramp = std::abs((turn - std::floor(turn)) * 6.0f - 3.0f) - 1.0f;
        return value * std::lerp(1.0f, std::clamp(ramp, 0.0f, 1.0f), saturation);
    };
    return {channel(0.0f), channel(2.0f / 3.0f), channel(1.0f / 3.0f), alpha};
}

Rgba mix(Rgba from, Rgba to, float amount) {
    return {std::lerp(from.r, to.r, amount), std::lerp(from.g, to.g, amount),
            std::lerp(from.b, to.b, amount), std::lerp(from.a, to.a, amount)};
}

Rgba with_alpha(Rgba color, float multiplier) {
    color.a *= multiplier;
    return color;
}

std::uint32_t argb(Rgba color) {
    return (byte(color.a) << 24u) | (byte(color.r) << 16u) | (byte(color.g) << 8u) | byte(color.b);
}

Rgba from_argb(std::uint32_t color) {
    return rgb8((color >> 16u) & 255u, (color >> 8u) & 255u, color & 255u, color >> 24u);
}

std::string hex_rgba(Rgba color) {
    char buffer[10]{};
    std::snprintf(buffer, sizeof(buffer), "#%02X%02X%02X%02X", byte(color.r),
                  byte(color.g), byte(color.b), byte(color.a));
    return buffer;
}

std::optional<Rgba> parse_hex(std::string_view text) {
    constexpr std::string_view whitespace = " \t\r\n";
    const auto start = text.find_first_not_of(whitespace);
    if (start == std::string_view::npos) return std::nullopt;
    text = text.substr(start, text.find_last_not_of(whitespace) - start + 1);
    if (text.starts_with('#')) text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8) return std::nullopt;
    std::uint32_t rgba{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), rgba, 16);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    if (text.size() == 6) rgba = (rgba << 8u) | 255u;
    return rgb8(rgba >> 24u, (rgba >> 16u) & 255u, (rgba >> 8u) & 255u, rgba & 255u);
}

void HueClock::advance(float seconds, float turns_per_second) {
    hue_ += seconds * turns_per_second;
    hue_ -= std::floor(hue_);
}

Rgba HueClock::color(const ColorSetting& setting) const {
    return setting.animated ? hsv(hue_, setting.saturation, setting.brightness, setting.base.a)
                            : setting.base;
}

} // namespace nfs
