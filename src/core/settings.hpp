#pragma once

#include "core/color.hpp"

#include <filesystem>

namespace nfs {

inline constexpr int default_menu_key = 0x2d; // VK_INSERT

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

std::filesystem::path default_settings_directory();
LoadSettingsResult load_settings(const std::filesystem::path& path);
bool save_settings(const std::filesystem::path& path, const Settings& settings);
bool is_menu_key(int key);

} // namespace nfs
