#include "settings.hpp"

#include <charconv>
#include <cmath>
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

template<class T>
bool number(std::string_view text, T& result, T min, T max) {
    if (text.empty()) return false;
    T parsed{};
    const auto [ptr, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (error != std::errc{} || ptr != text.data() + text.size() ||
        !std::isfinite(static_cast<double>(parsed)) || parsed < min || parsed > max) {
        return false;
    }
    result = parsed;
    return true;
}

} // namespace

bool is_menu_key(int key) {
    // INI v1 stores Windows virtual-key codes as integers.
    constexpr int end = 0x23, f1 = 0x70, f11 = 0x7a;
    return key == default_menu_key || key == end || (key >= f1 && key <= f11);
}

LoadSettingsResult parse_settings(std::string_view input) {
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
            if (!number(value, version, 1, 1000000) || version_seen) {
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
            valid = number(value, animated, 0, 1);
            if (valid) settings.accent.animated = animated != 0;
        } else if (key == "rgb_rate") {
            valid = number(value, settings.accent.rate, 0.05f, 1.0f);
        } else if (key == "rgb_saturation") {
            valid = number(value, settings.accent.saturation, 0.0f, 1.0f);
        } else if (key == "rgb_brightness") {
            valid = number(value, settings.accent.brightness, 0.0f, 1.0f);
        } else if (key == "blur") {
            valid = number(value, settings.blur, 0.0f, 100.0f);
        } else if (key == "opacity") {
            valid = number(value, settings.opacity, 55.0f, 100.0f);
        } else if (key == "animation_speed") {
            valid = number(value, settings.animation_speed, 0.25f, 2.0f);
        } else if (key == "scale") {
            valid = number(value, settings.scale, 0.85f, 1.5f);
        } else if (key == "position_x") {
            valid = number(value, settings.position_x, 0.0f, 1.0f);
        } else if (key == "position_y") {
            valid = number(value, settings.position_y, 0.0f, 1.0f);
        } else if (key == "menu_key") {
            int menu_key{};
            valid = number(value, menu_key, 0, 255) && is_menu_key(menu_key);
            if (valid) settings.menu_key = menu_key;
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
