#include "settings_storage.hpp"

#include <Windows.h>

#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {

void require(bool passed, const char* reason) {
    if (!passed) throw std::runtime_error(reason);
}

struct FixtureFile {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("nfs2015-settings-storage-" + std::to_string(GetCurrentProcessId()) + ".ini");
    ~FixtureFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
};

void storage() {
    using namespace nfs;
    const FixtureFile fixture;
    require(load_settings(fixture.path).status == SettingsStatus::missing, "Missing file was not recoverable");

    Settings written;
    written.blur = 93.25f;
    written.menu_key = VK_F7;
    require(save_settings(fixture.path, written), "Settings could not be saved");
    const auto reload = load_settings(fixture.path);
    require(reload.status == SettingsStatus::loaded && reload.settings.blur == written.blur &&
            reload.settings.menu_key == written.menu_key, "Saved settings did not round trip");
    auto invalid = written;
    invalid.opacity = 75.0f;
    invalid.position_y = 1.1f;
    require(!save_settings(fixture.path, invalid) && load_settings(fixture.path).settings == reload.settings,
            "An invalid settings snapshot modified the previous file");
    {
        std::ifstream file(fixture.path, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(file), {}};
        require(bytes.starts_with("version=1\r\n") && bytes.ends_with("\r\nmenu_key=118\r\n"),
                "Windows settings bytes changed");
    }
    {
        std::ofstream file(fixture.path, std::ios::trunc);
        file << "version=2\nopacity=59\n";
    }
    require(load_settings(fixture.path).status == SettingsStatus::unsupported,
            "Unrecognized file version was loaded");
    require(save_settings(fixture.path, Settings{}) && load_settings(fixture.path).status == SettingsStatus::loaded,
            "Explicit reset did not replace the versioned configuration");
    const HANDLE lock = CreateFileW(fixture.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(lock != INVALID_HANDLE_VALUE, "Could not arrange sharing failure");
    const bool swapped = save_settings(fixture.path, written);
    CloseHandle(lock);
    require(!swapped && load_settings(fixture.path).settings.blur == Settings{}.blur,
            "A blocked replacement modified the previous settings");

    {
        std::ofstream file(fixture.path, std::ios::trunc | std::ios::binary);
        file << "version=1\n#" << std::string(max_settings_size, ' ');
    }
    require(load_settings(fixture.path).status == SettingsStatus::unreadable, "Oversized file was accepted");
}

} // namespace

int main() {
    try {
        storage();
        std::cout << "Windows INI storage, format and atomic replacement passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
