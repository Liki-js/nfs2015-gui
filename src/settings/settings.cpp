#include "settings.hpp"

#include <charconv>
#include <iomanip>
#include <locale>
#include <ostream>

namespace nfs {
namespace {

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    return first == std::string_view::npos ? std::string_view{}
                                          : text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

template<class T, class Accepts>
bool number(std::string_view text, T& result, Accepts accepts) {
    if (text.empty()) return false;
    T parsed{};
    const auto [ptr, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (error != std::errc{} || ptr != text.data() + text.size() || !accepts(parsed)) {
        return false;
    }
    result = parsed;
    return true;
}

bool number(std::string_view text, float& result, SettingRange range) {
    return number(text, result, [range](float value) { return range.contains(value); });
}

} // namespace

bool is_menu_key(int key) {
    // INI v1 stores Windows virtual-key codes as integers.
    constexpr int end = 0x23, f1 = 0x70, f11 = 0x7a;
    return key == default_menu_key || key == end || (key >= f1 && key <= f11);
}

bool valid_settings(const Settings& settings) {
    using namespace setting_limits;
    const auto& accent = settings.accent;
    const auto& color = accent.base;
    return unit.contains(color.r) && unit.contains(color.g) && unit.contains(color.b) && unit.contains(color.a) &&
        rgb_rate.contains(accent.rate) && unit.contains(accent.saturation) && unit.contains(accent.brightness) &&
        blur.contains(settings.blur) && opacity.contains(settings.opacity) &&
        animation_speed.contains(settings.animation_speed) && scale.contains(settings.scale) &&
        unit.contains(settings.position_x) && unit.contains(settings.position_y) && is_menu_key(settings.menu_key);
}

LoadSettingsResult parse_settings(std::string_view input) {
    using namespace setting_limits;
    if (input.size() > max_settings_size) return {{}, SettingsStatus::unreadable};
    LoadSettingsResult result{{}, SettingsStatus::loaded};
    auto& settings = result.settings;
    bool version_seen = false;
    if (input.starts_with("\xEF\xBB\xBF")) input.remove_prefix(3);
    while (!input.empty()) {
        const auto newline = input.find('\n');
        const auto line = trim(input.substr(0, newline));
        input = newline == std::string_view::npos ? std::string_view{} : input.substr(newline + 1);
        if (line.empty() || line.starts_with('#')) continue;

        const auto separator = line.find('=');
        if (separator == std::string_view::npos) {
            result.status = SettingsStatus::repaired;
            continue;
        }
        const auto key = trim(line.substr(0, separator));
        const auto value = trim(line.substr(separator + 1));
        bool valid = true;
        if (key == "version") {
            int version{};
            if (!number(value, version, [](int v) { return v >= 1 && v <= 1000000; }) || version_seen) {
                return {{}, SettingsStatus::unreadable};
            }
            if (version != 1) return {{}, SettingsStatus::unsupported};
            version_seen = true;
        } else if (key == "accent") {
            const auto parsed = parse_hex(value);
            valid = parsed.has_value();
            if (parsed) settings.accent.base = *parsed;
        } else if (key == "animated_rgb") {
            int animated{};
            valid = number(value, animated, [](int v) { return v == 0 || v == 1; });
            if (valid) settings.accent.animated = animated != 0;
        } else if (key == "rgb_rate") {
            valid = number(value, settings.accent.rate, rgb_rate);
        } else if (key == "rgb_saturation") {
            valid = number(value, settings.accent.saturation, unit);
        } else if (key == "rgb_brightness") {
            valid = number(value, settings.accent.brightness, unit);
        } else if (key == "blur") {
            valid = number(value, settings.blur, blur);
        } else if (key == "opacity") {
            valid = number(value, settings.opacity, opacity);
        } else if (key == "animation_speed") {
            valid = number(value, settings.animation_speed, animation_speed);
        } else if (key == "scale") {
            valid = number(value, settings.scale, scale);
        } else if (key == "position_x") {
            valid = number(value, settings.position_x, unit);
        } else if (key == "position_y") {
            valid = number(value, settings.position_y, unit);
        } else if (key == "menu_key") {
            valid = number(value, settings.menu_key, is_menu_key);
        }
        if (!valid) result.status = SettingsStatus::repaired;
    }
    return version_seen ? result : LoadSettingsResult{{}, SettingsStatus::unreadable};
}

void write_settings(std::ostream& output, const Settings& settings) {
    output.imbue(std::locale::classic());
    output << std::setprecision(9)
           << "version=1\naccent=" << hex_rgba(settings.accent.base)
           << "\nanimated_rgb=" << (settings.accent.animated ? 1 : 0)
           << "\nrgb_rate=" << settings.accent.rate
           << "\nrgb_saturation=" << settings.accent.saturation
           << "\nrgb_brightness=" << settings.accent.brightness
           << "\nblur=" << settings.blur << "\nopacity=" << settings.opacity
           << "\nanimation_speed=" << settings.animation_speed
           << "\nscale=" << settings.scale
           << "\nposition_x=" << settings.position_x << "\nposition_y=" << settings.position_y
           << "\nmenu_key=" << settings.menu_key << '\n';
}

} // namespace nfs
