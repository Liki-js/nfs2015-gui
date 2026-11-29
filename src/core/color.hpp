#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace nfs {

struct Rgba {
    float r{}, g{}, b{}, a{1.0f};
    bool operator==(const Rgba&) const = default;
};

struct ColorSetting {
    Rgba base;
    bool animated{};
    float rate{0.20f};
    float saturation{0.73f};
    float brightness{1.0f};
    bool operator==(const ColorSetting&) const = default;
};

Rgba rgb8(unsigned red, unsigned green, unsigned blue, unsigned alpha = 255);
Rgba hsv(float hue, float saturation, float value, float alpha = 1.0f);
Rgba mix(Rgba from, Rgba to, float amount);
Rgba with_alpha(Rgba color, float multiplier);
std::uint32_t argb(Rgba color);
Rgba from_argb(std::uint32_t color);
std::string hex_rgba(Rgba color);
std::optional<Rgba> parse_hex(std::string_view text);

class HueClock {
public:
    void advance(float seconds, float turns_per_second);
    [[nodiscard]] Rgba color(const ColorSetting& setting) const;

private:
    float hue_{0.075f};
};

} // namespace nfs
