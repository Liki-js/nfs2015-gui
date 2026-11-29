#pragma once

#include "color.hpp"

#include <cstddef>
#include <iosfwd>
#include <string_view>

namespace nfs {

inline constexpr int default_menu_key = 0x2d; // VK_INSERT
inline constexpr std::size_t max_settings_size = 16 * 1024;

struct Settings {
    ColorSetting accent{rgb8(255, 164, 98)};
    float blur{60.0f};
    float opacity{83.0f};
    float animation_speed{1.0f};
    float scale{1.0f};
    float position_x{0.5f};
    float position_y{0.5f};
    int menu_key{default_menu_key};
};

enum class SettingsStatus { loaded, missing, repaired, unsupported, unreadable };

struct LoadSettingsResult {
    Settings settings;
    SettingsStatus status{SettingsStatus::missing};
};

bool is_menu_key(int key);
LoadSettingsResult parse_settings(std::string_view input);
void write_settings(std::ostream& output, const Settings& settings);

} // namespace nfs
