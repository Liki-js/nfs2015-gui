#include "core/color.hpp"
#include "core/settings.hpp"
#include "gui/animation.hpp"
#include "gui/geometry.hpp"

#include <Windows.h>

#include <cmath>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

void require(bool passed, const char* reason) {
    if (!passed) throw std::runtime_error(reason);
}

bool approximately(float x, float y, float tolerance = 0.0001f) {
    return std::abs(x - y) < tolerance;
}

struct FixtureFile {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("nfs2015-stage01-settings-" + std::to_string(GetCurrentProcessId()) + ".ini");
    ~FixtureFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
};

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
}

void settings() {
    using namespace nfs;
    const FixtureFile fixture;
    require(load_settings(fixture.path).status == SettingsStatus::missing, "Missing file was not recoverable");
    Settings written;
    written.accent = {rgb8(9, 40, 120, 80), true, 0.91f, 0.21f, 0.51f};
    written.blur = 93.25f;
    written.opacity = 77.1f;
    written.animation_speed = 1.35f;
    written.scale = 1.4f;
    written.position_x = 0.73f;
    written.position_y = 0.06f;
    written.menu_key = VK_F7;
    require(save_settings(fixture.path, written), "Settings could not be saved");
    const auto reload = load_settings(fixture.path);
    const auto& read = reload.settings;
    require(reload.status == SettingsStatus::loaded && argb(read.accent.base) == 0x50092878u &&
            read.accent.animated && approximately(read.accent.rate, 0.91f) && approximately(read.accent.saturation, 0.21f) &&
            approximately(read.accent.brightness, 0.51f) && approximately(read.blur, 93.25f) && approximately(read.opacity, 77.1f) &&
            approximately(read.animation_speed, 1.35f) && approximately(read.scale, 1.4f) && approximately(read.position_x, 0.73f) &&
            approximately(read.position_y, 0.06f) && read.menu_key == VK_F7, "Valid settings round trip lost values");
    {
        std::ofstream file(fixture.path, std::ios::trunc);
        file << "version=1\nblur=nan\nopacity=180\nscale=1.25\nposition_x=\nmenu_key=27\nno equals\naccent=#09080706\n";
    }
    const auto repaired = load_settings(fixture.path);
    require(repaired.status == SettingsStatus::repaired && approximately(repaired.settings.blur, 60) &&
            approximately(repaired.settings.opacity, 83) && approximately(repaired.settings.scale, 1.25f) &&
            approximately(repaired.settings.position_x, 0.5f) && repaired.settings.menu_key == VK_INSERT &&
            argb(repaired.settings.accent.base) == 0x06090807u, "Malformed configuration was not safely repaired");
    {
        std::ofstream file(fixture.path, std::ios::trunc);
        file << "version=2\nopacity=59\n";
    }
    const auto newer = load_settings(fixture.path);
    require(newer.status == SettingsStatus::unsupported && approximately(newer.settings.opacity, 83),
            "Unrecognized file version was loaded");
    require(save_settings(fixture.path, Settings{}) && load_settings(fixture.path).status == SettingsStatus::loaded,
            "Explicit reset did not replace the versioned configuration");
    HANDLE lock = CreateFileW(fixture.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(lock != INVALID_HANDLE_VALUE, "Could not arrange sharing failure");
    const bool swapped = save_settings(fixture.path, written);
    CloseHandle(lock);
    require(!swapped && approximately(load_settings(fixture.path).settings.blur, 60),
            "A blocked replacement modified the previous settings");
}

} // namespace

int main() {
    try {
        colors();
        animation();
        geometry();
        settings();
        std::cout << "Color conversions, slider geometry, DPI, elapsed-time animations and settings lifecycle passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
