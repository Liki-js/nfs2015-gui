#pragma once

#include "color.hpp"

#include <cstddef>
#include <iosfwd>
#include <string_view>

namespace nfs {

inline constexpr int default_menu_key = 0x2d; // VK_INSERT
inline constexpr std::size_t max_settings_size = 16 * 1024;

struct SettingRange {
    float min, max;

    [[nodiscard]] constexpr bool contains(float value) const {
        return value >= min && value <= max;
    }
};

namespace setting_limits {

inline constexpr SettingRange unit{0.0f, 1.0f};
inline constexpr SettingRange blur{0.0f, 100.0f};
inline constexpr SettingRange opacity{55.0f, 100.0f};
inline constexpr SettingRange animation_speed{0.25f, 2.0f};
inline constexpr SettingRange scale{0.85f, 1.5f};
inline constexpr SettingRange rgb_rate{0.05f, 1.0f};

} // namespace setting_limits

struct Settings {
    ColorSetting accent{rgb8(255, 164, 98)};
    float blur{60.0f};
    float opacity{83.0f};
    float animation_speed{1.0f};
    float scale{1.0f};
    float position_x{0.5f};
    float position_y{0.5f};
    int menu_key{default_menu_key};
    bool operator==(const Settings&) const = default;
};

enum class SettingsStatus { loaded, missing, repaired, unsupported, unreadable };

struct LoadSettingsResult {
    Settings settings;
    SettingsStatus status{SettingsStatus::missing};
};

bool is_menu_key(int key);
[[nodiscard]] bool valid_settings(const Settings& settings);
LoadSettingsResult parse_settings(std::string_view input);
void write_settings(std::ostream& output, const Settings& settings);

} // namespace nfs
