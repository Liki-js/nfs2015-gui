#include "color.hpp"
#include "settings.hpp"
#include "animation.hpp"
#include "geometry.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace {

void require(bool passed, const char* reason) {
    if (!passed) throw std::runtime_error(reason);
}

bool approximately(float x, float y, float tolerance = 0.0001f) {
    return std::abs(x - y) < tolerance;
}

void colors() {
    using namespace nfs;
    const auto mixed = parse_hex(" \t#12aB34cD\r\n");
    require(mixed && hex_rgba(*mixed) == "#12AB34CD", "RGBA components or case were reordered");
    require(argb(*mixed) == 0xCD12AB34u && hex_rgba(from_argb(0xCD12AB34u)) == "#12AB34CD",
            "ARGB conversion lost channel order");
    require(parse_hex("12AB34") && approximately(parse_hex("12AB34")->a, 1), "RGB input did not become opaque");
    require(!parse_hex("#12XX34") && !parse_hex("#123") && !parse_hex("  ") && !parse_hex("+1AABB"),
            "Invalid hex survived validation");
    require(hex_rgba(hsv(1.0f / 3.0f, 1, 1, 128.0f / 255.0f)) == "#00FF0080", "HSV green or alpha is wrong");
    require(hex_rgba(hsv(-1.0f / 3.0f, 1, 1)) == "#0000FFFF", "Hue wrap is discontinuous");
    require(hex_rgba(hsv(0.9f, 0, 0.5f)) == "#808080FF", "HSV gray unexpectedly has saturation");

    HueClock short_frames, long_frame;
    ColorSetting color{*mixed, true, 0.25f, 0.7f, 0.8f};
    for (int step = 0; step < 120; ++step) short_frames.advance(1.0f / 120.0f, color.rate);
    long_frame.advance(1.0f, color.rate);
    require(hex_rgba(short_frames.color(color)) == hex_rgba(long_frame.color(color)),
            "RGB depends on frame count");
    color.animated = false;
    require(hex_rgba(long_frame.color(color)) == "#12AB34CD", "Disabling RGB failed to restore the static color");
}

void animation() {
    using namespace nfs::gui;
    require(approximately(ease(0.5f, Easing::in), 0.125f) && approximately(ease(0.5f, Easing::out), 0.875f),
            "Easing curve does not match its midpoint");
    Transition transition;
    transition.advance(1, 0.10f, 0.24f, Easing::out);
    const float open = transition.value();
    transition.advance(0, 0, 0.20f, Easing::in_out);
    require(approximately(transition.value(), open), "Reversing an opening animation jumped");
    transition.advance(0, 0.20f, 0.20f, Easing::in_out);
    require(transition.value() == 0, "Menu did not reach fully closed");
    float steps = 0;
    for (int step = 0; step < 8; ++step) steps = smooth(steps, 1, 0.15f, 0.01f);
    require(approximately(steps, smooth(0, 1, 0.15f, 0.08f)), "Exponential smoothing changed with frame pacing");

    Animations cache;
    cache.begin(0.016f, 1);
    for (unsigned id = 1; id < 1500; ++id) cache.follow(id, Channel::hover, 1, 0.15f, 0);
    for (int frame = 0; frame < 361; ++frame) {
        cache.begin(0.016f, 1);
        cache.follow(42, Channel::hover, 1, 0.15f, 0);
    }
    require(cache.size() == 1, "Inactive widget tracks were not evicted");
    for (const int fps : {30, 60, 120, 144, 240}) {
        Animations pacing;
        Transition menu;
        const float step = 1.0f / static_cast<float>(fps);
        float marker = 0.0f;
        for (int frame = 0; frame < fps / 2; ++frame) {
            pacing.begin(step, 1.0f);
            menu.advance(1.0f, pacing.seconds(), 0.24f, Easing::out);
            marker = pacing.follow(1, Channel::fill, 1.0f, 0.10f, 0.0f);
        }
        require(menu.value() == 1.0f && marker == 1.0f, "A settled animation depends on frame rate");
        pacing.begin(7.0f, 1.0f);
        require(approximately(pacing.seconds(), 0.1f), "Large DeltaTime was not handled");
        pacing.begin(0.0f, 1.0f, true);
        require(pacing.follow(1, Channel::fill, 0.27f, 1.0f, 1.0f) == 0.27f,
                "Reduced-motion mode did not snap without a time step");
    }
}

void geometry() {
    using namespace nfs::gui;
    const auto rail = slider_rail(22, 452, 7);
    require(approximately(rail.first, 27.5f) && approximately(rail.last, 446.5f),
            "Unexpected rail geometry at 1x");
    for (const double amount : {0.0, 0.25, 0.5, 0.75, 1.0}) {
        require(std::abs(rail.fraction_at(rail.at(amount)) - amount) < 0.00001,
                "Rail and pointer mapping disagreed");
        require(slider_fraction(-20 + 40 * amount, -20, 20) == amount &&
                slider_fraction(17 + 4 * amount, 17, 21) == amount &&
                slider_fraction(100 + 100 * amount, 100, 200) == amount,
                "Negative, offset or short ranges did not normalize");
    }
    require(slider_fraction(2, 5, 5) == 0 && slider_fraction(-100, -20, 20) == 0 &&
            slider_fraction(100, -20, 20) == 1 && slider_fraction(std::numeric_limits<double>::quiet_NaN(), 0, 1) == 0,
            "Invalid or out-of-range normalization did not clamp");
    require(slider_rail(0, 2, 7).fraction_at(1) == 0 && rail.fraction_at(-50) == 0 && rail.fraction_at(800) == 1,
            "Narrow or out-of-bounds input overflowed the rail");
    require(approximately(effective_scale(1.5f, 1.0f, 1280, 720), 1.5f) &&
            approximately(effective_scale(2, 1.25f, 1920, 1080), 2.5f) &&
            approximately(effective_scale(2, 1.5f, 1280, 480), 480.0f / 245.0f),
            "DPI and preference were applied incorrectly");
    struct ScaleCase { Extent size; float automatic; };
    for (const auto& test : {ScaleCase{{1280, 720}, 0.80f}, {{1280, 1024}, 1024.0f / 1080},
            {{1920, 1080}, 1.0f}, {{2560, 1440}, 4.0f / 3}, {{3440, 1440}, 4.0f / 3},
            {{3840, 2160}, 2.0f}, {{5120, 2880}, 8.0f / 3}, {{1024, 768}, 0.80f},
            {{1279, 799}, 0.80f}}) {
        require(approximately(adaptive_scale(test.size, 1.0f), test.automatic), "Unexpected automatic scale");
        float previous = 0.0f;
        for (const float preference : {0.85f, 0.97f, 1.0f, 1.13f, 1.31f, 1.5f}) {
            const float scale = adaptive_scale(test.size, preference);
            require(scale >= previous && scale <= preference * test.automatic + 0.001f &&
                    674.0f * scale <= test.size.width + 0.001f &&
                    614.0f * scale <= 0.90f * test.size.height + 0.001f,
                    "Scale exceeded the available area or moved backward");
            previous = scale;
        }
    }
    require(approximately(adaptive_scale({1280, 720}, 0.85f), 0.68f) &&
            approximately(adaptive_scale({1280, 720}, 1.50f), 648.0f / 614.0f) &&
            approximately(adaptive_scale({435, 320}, 1.0f), 0.64f) &&
            approximately(adaptive_scale({5120, 2880}, 1.50f), 4.0f),
            "The reference, fit or compact scale changed");
    require(adaptive_scale({220, 100}, 1.0f) == 0.0f &&
            adaptive_scale({0, 800}, 1.0f) == 0.0f &&
            adaptive_scale({1280, std::numeric_limits<float>::quiet_NaN()}, 1.0f) == 0.0f,
            "Invalid geometry admitted a layout");

    constexpr OutputGeometry output{{1280, 1024}, {{160, 90}, {1600, 900}}};
    const auto layout = output.layout();
    const auto center = output.to_layout({960, 540});
    const auto frame = output.framebuffer_scale();
    require(output.contains({160, 90}) && !output.contains({1760, 990}) && !output.contains({159, 90}) &&
            output.to_layout({160, 90}) == Point{} && approximately(layout.width / layout.height, 16.0f / 9) &&
            approximately(center.x * frame.x, 640.0f) && approximately(center.y * frame.y, 512.0f) &&
            output.to_layout({159, 100}).x < 0.0f,
            "Offset presentation, inverse projection or captured release mapping is wrong");
}

void settings() {
    using namespace nfs;
    Settings written;
    written.accent = {rgb8(9, 40, 120, 80), true, 0.91f, 0.21f, 0.51f};
    written.blur = 93.25f;
    written.opacity = 77.1f;
    written.animation_speed = 1.35f;
    written.scale = 1.4f;
    written.position_x = 0.73f;
    written.position_y = 0.06f;
    constexpr int f7 = 0x76; // INI v1 virtual-key value.
    written.menu_key = f7;
    std::ostringstream output;
    write_settings(output, written);
    require(output.good() && output.view().starts_with("version=1\naccent=#09287850\n"),
            "Serialization changed the version or accent format");
    const auto reload = parse_settings(output.view());
    const auto& read = reload.settings;
    require(reload.status == SettingsStatus::loaded && argb(read.accent.base) == 0x50092878u &&
            read.accent.animated && approximately(read.accent.rate, 0.91f) && approximately(read.accent.saturation, 0.21f) &&
            approximately(read.accent.brightness, 0.51f) && approximately(read.blur, 93.25f) && approximately(read.opacity, 77.1f) &&
            approximately(read.animation_speed, 1.35f) && approximately(read.scale, 1.4f) && approximately(read.position_x, 0.73f) &&
            approximately(read.position_y, 0.06f) && read.menu_key == f7, "Valid settings round trip lost values");
    const auto repaired = parse_settings(
        "version=1\nblur=nan\nopacity=180\nscale=1.25\nposition_x=\nmenu_key=27\nno equals\naccent=#09080706\n");
    require(repaired.status == SettingsStatus::repaired && approximately(repaired.settings.blur, 60) &&
            approximately(repaired.settings.opacity, 83) && approximately(repaired.settings.scale, 1.25f) &&
            approximately(repaired.settings.position_x, 0.5f) && repaired.settings.menu_key == default_menu_key &&
            argb(repaired.settings.accent.base) == 0x06090807u, "Malformed configuration was not safely repaired");
    const auto newer = parse_settings("version=2\nopacity=59\n");
    require(newer.status == SettingsStatus::unsupported && approximately(newer.settings.opacity, 83),
            "Unrecognized file version was loaded");
    const auto legacy = parse_settings("\xEF\xBB\xBF" " version = 1\r\nunknown_key=value\r\nmenu_key=35\r\n");
    require(legacy.status == SettingsStatus::loaded && legacy.settings.menu_key == 0x23,
            "BOM, CRLF, unknown fields or End stopped working");
    require(is_menu_key(0x70) && is_menu_key(0x7a) && !is_menu_key(0x6f) && !is_menu_key(0x7b),
            "Function-key limits changed");
    require(parse_settings("version=1\nversion=1\n").status == SettingsStatus::unreadable &&
            parse_settings("blur=15\n").status == SettingsStatus::unreadable &&
            parse_settings(std::string(max_settings_size + 1, ' ')).status == SettingsStatus::unreadable,
            "Invalid version or oversized input was accepted");

    const auto endpoints = parse_settings(
        "version=1\naccent=#0000FFFF\nblur=0\nblur=nan\nopacity=100\nanimation_speed=0.25\n"
        "scale=1.5\nscale=inf\nposition_x=0\nposition_y=1\nrgb_rate=0.05\nrgb_saturation=0\nrgb_brightness=1\n");
    require(endpoints.status == SettingsStatus::repaired && endpoints.settings.blur == 0.0f &&
            endpoints.settings.scale == 1.5f && valid_settings(endpoints.settings),
            "INI v1 did not retain valid endpoints when a later occurrence was invalid");
    require(valid_settings(Settings{}) && valid_settings(written) && valid_settings(read) &&
            valid_settings(repaired.settings), "A configuration accepted by the INI codec failed validation");

    constexpr auto infinity = std::numeric_limits<float>::infinity();
    constexpr auto nan = std::numeric_limits<float>::quiet_NaN();
    for (const auto [member, bad_value] : {std::pair{&Settings::blur, -infinity}, {&Settings::opacity, 54.0f},
            {&Settings::animation_speed, 2.1f}, {&Settings::scale, nan}, {&Settings::position_x, -0.1f},
            {&Settings::position_y, infinity}}) {
        auto invalid = written;
        invalid.*member = bad_value;
        require(!valid_settings(invalid), "Validator accepted an invalid appearance or position value");
    }
    for (const auto component : {&Rgba::r, &Rgba::g, &Rgba::b, &Rgba::a}) {
        auto invalid = written;
        invalid.accent.base.*component = 1.1f;
        require(!valid_settings(invalid), "Validator accepted a channel outside the supported color range");
    }
    for (const auto [member, bad_value] : {std::pair{&ColorSetting::rate, 0.0f},
            {&ColorSetting::saturation, -0.1f}, {&ColorSetting::brightness, nan}}) {
        auto invalid = written;
        invalid.accent.*member = bad_value;
        require(!valid_settings(invalid), "Validator accepted an invalid animated color parameter");
    }
    written.menu_key = 0x1b;
    require(!valid_settings(written), "Validator accepted an unsupported menu key");
}

} // namespace

int main() {
    try {
        colors();
        animation();
        geometry();
        settings();
        std::cout << "Color conversions, slider geometry, DPI, elapsed-time animations and the INI codec passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
