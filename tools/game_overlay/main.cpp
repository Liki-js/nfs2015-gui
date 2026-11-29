#include "overlay.hpp"
#include "settings_storage.hpp"

#include <Shellapi.h>
#include <imgui_impl_win32.h>
#include <winrt/base.h>

#include <cstdio>
#include <format>
#include <memory>
#include <stdexcept>

namespace nfs::overlay {
namespace {

struct Launch {
    bool reset{}, capture{true}, verify_game{};
    std::filesystem::path output;
};

Launch arguments() {
    int count{};
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> args(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!args) throw std::runtime_error("Could not read the command line.");
    Launch result;
    for (int i = 1; i < count; ++i) {
        const std::wstring_view arg(args.get()[i]);
        if (arg == L"--reset-settings") result.reset = true;
        else if (arg == L"--no-blur") result.capture = false;
        else if ((arg == L"--verify" || arg == L"--verify-game") && i + 1 < count && result.output.empty()) {
            result.verify_game = arg == L"--verify-game";
            result.output = args.get()[++i];
        } else {
            throw std::runtime_error("Supported parameters: --reset-settings, --no-blur, --verify <folder>, --verify-game <folder>.");
        }
    }
    return result;
}

std::filesystem::path executable_path() {
    std::vector<wchar_t> executable(32768);
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (length == 0 || length == executable.size()) throw std::runtime_error("Could not locate the overlay executable.");
    return std::filesystem::path(std::wstring_view(executable.data(), length));
}

struct Apartment {
    Apartment() { winrt::init_apartment(winrt::apartment_type::single_threaded); }
    ~Apartment() { winrt::uninit_apartment(); }
};

void failure(const char* error, bool quiet) {
    std::fprintf(stderr, "%s\n", error);
    if (quiet) return;
    try {
        const auto folder = default_settings_directory() / L"Overlay";
        Log log(folder / L"last-error.log");
        log.warn(error);
    } catch (const std::exception&) {
    }
    const auto message = winrt::to_hstring(error);
    MessageBoxW(nullptr, message.c_str(), L"NFS 2015 External Overlay", MB_OK | MB_ICONERROR);
}

} // namespace
} // namespace nfs::overlay

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR command, _In_ int) {
    using namespace nfs;
    using namespace nfs::overlay;
    const std::wstring_view command_line(command);
    const bool fixture = command_line == L"--verification-fixture";
    const bool quiet = fixture || command_line.find(L"--verify") != std::wstring_view::npos;
    try {
        ImGui_ImplWin32_EnableDpiAwareness();
        if (fixture) {
            run_verification_fixture(instance);
            return 0;
        }
        Apartment apartment;
        const auto options = arguments();
        const auto executable = executable_path();
        if (!options.output.empty()) {
            Log log(options.output / L"overlay.log");
            verify(instance, executable, options.output, options.verify_game, log);
            return 0;
        }
        const auto directory = default_settings_directory() / L"Overlay";
        // A second instance would compete for the same hotkey and settings file.
        const auto close_handle = [](void* handle) { if (handle) CloseHandle(handle); };
        const std::unique_ptr<void, decltype(close_handle)> instance_lock(
            CreateMutexW(nullptr, FALSE, L"Local\\NFS2015ExternalOverlay"), close_handle);
        if (!instance_lock || GetLastError() == ERROR_ALREADY_EXISTS) {
            throw std::runtime_error("An external overlay is already running in this Windows session.");
        }
        Log log(directory / L"overlay.log");
        const auto config = directory / L"settings.ini";
        const auto loaded = options.reset ? LoadSettingsResult{} : load_settings(config);
        if (loaded.status == SettingsStatus::repaired) log.warn("Ignored invalid preference fields.");
        auto target = Target::find_game();
        log.info(std::format("NFS 2015 external overlay, shared GUI {}. Target executable {}.",
                            NFS_GUI_VERSION, winrt::to_string(target.executable().wstring())));
        Overlay overlay(instance, std::move(target), loaded.settings, log, {options.capture});
        overlay.initialize(executable.parent_path() / L"assets" / L"fonts");
        overlay.run();
        if (loaded.status != SettingsStatus::unsupported && loaded.status != SettingsStatus::unreadable &&
            !save_settings(config, overlay.settings())) log.warn("Could not save the overlay preferences.");
        return 0;
    } catch (const winrt::hresult_error& error) {
        failure(winrt::to_string(error.message()).c_str(), quiet);
    } catch (const std::exception& error) {
        failure(error.what(), quiet);
    }
    return 1;
}
