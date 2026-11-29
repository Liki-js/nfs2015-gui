#pragma once

#include "settings.hpp"

#include <filesystem>

namespace nfs {

std::filesystem::path default_settings_directory();
LoadSettingsResult load_settings(const std::filesystem::path& path);
bool save_settings(const std::filesystem::path& path, const Settings& settings);

} // namespace nfs
