#include "settings_storage.hpp"

#include <Windows.h>
#include <ShlObj.h>

#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

namespace nfs {
namespace {

struct TempFile {
    std::filesystem::path path;
    ~TempFile() { if (!path.empty()) DeleteFileW(path.c_str()); }
};

} // namespace

std::filesystem::path default_settings_directory() {
    PWSTR raw = nullptr;
    const HRESULT result = SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> folder(raw, CoTaskMemFree);
    if (FAILED(result) || !folder) throw std::runtime_error("Local AppData is unavailable");
    return std::filesystem::path(folder.get()) / L"NFS2015Gui";
}

LoadSettingsResult load_settings(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) {
        return {{}, error == std::errc::no_such_file_or_directory ? SettingsStatus::missing
                                                                  : SettingsStatus::unreadable};
    }
    if (size > max_settings_size) return {{}, SettingsStatus::unreadable};
    std::ifstream file(path, std::ios::binary);
    if (!file) return {{}, SettingsStatus::unreadable};
    std::string data(static_cast<std::size_t>(size), '\0');
    file.read(data.data(), static_cast<std::streamsize>(data.size()));
    if (!file || file.peek() != std::char_traits<char>::eof() || file.bad()) {
        return {{}, SettingsStatus::unreadable};
    }
    return parse_settings(data);
}

bool save_settings(const std::filesystem::path& path, const Settings& settings) {
    if (!valid_settings(settings)) return false;
    std::error_code error;
    const auto destination = std::filesystem::absolute(path, error);
    if (error) return false;
    const auto directory = destination.parent_path();
    std::filesystem::create_directories(directory, error);
    if (error) return false;

    GUID id{};
    wchar_t suffix[39]{};
    if (FAILED(CoCreateGuid(&id)) || StringFromGUID2(id, suffix, 39) == 0) return false;
    TempFile staged{directory / (std::wstring(L"nfs-") + suffix + L".tmp")};
    std::ofstream file(staged.path, std::ios::trunc);
    write_settings(file, settings);
    file.close();
    if (!file || !MoveFileExW(staged.path.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return false;
    }
    staged.path.clear();
    return true;
}

} // namespace nfs
