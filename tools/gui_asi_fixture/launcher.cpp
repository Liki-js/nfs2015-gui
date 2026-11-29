#include "fixture_api.hpp"

#include <shellapi.h>

#include <bit>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

std::filesystem::path fixture_directory() {
    wchar_t executable[32768]{};
    const auto length = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
    if (!length || length == std::size(executable)) throw std::runtime_error("Cannot locate the ASI fixture");
    return std::filesystem::path(executable).parent_path();
}

void require_test_arguments() {
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> args(
        CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (args && count >= 3) {
        const std::wstring_view mode(args.get()[1]);
        const std::filesystem::path output(args.get()[2]);
        if ((mode == L"--verify" || (mode == L"--capframex" && count >= 4)) && output.is_absolute()) {
            for (int index = 3; index < count; ++index) {
                const std::wstring_view option(args.get()[index]);
                if (option == L"--verify" || option == L"--capframex") {
                    throw std::runtime_error("The fixture requires exactly one test mode");
                }
            }
            return;
        }
    }
    throw std::runtime_error("Use --verify <absolute directory> or --capframex <absolute directory> <profile>");
}

template <typename Function>
Function required_export(HMODULE module, const char* name) {
    const auto entry = GetProcAddress(module, name);
    if (!entry) throw std::runtime_error(name);
    return std::bit_cast<Function>(entry);
}

} // namespace

int main() {
    using namespace nfs::asi_fixture;
    try {
        require_test_arguments();
        const auto directory = fixture_directory();
        std::filesystem::current_path(directory);
        const auto path = directory / L"dinput8.dll";
        const auto plugin_path = directory / L"plugins" / L"NFS2015GuiFixture.asi";
        if (!std::filesystem::is_regular_file(path)) {
            throw std::runtime_error("The fixture's local x64 UASIL file is missing");
        }
        const auto loader = LoadLibraryExW(path.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!loader) {
            const auto error = GetLastError();
            std::fprintf(stderr, "The fixture's explicit UASIL load failed (Windows error %lu).\n", error);
            return 2;
        }
        if (!required_export<bool (WINAPI*)()>(loader, "IsUltimateASILoader")()) {
            throw std::runtime_error("The fixture loader is not Ultimate ASI Loader");
        }
        if (GetModuleHandleW(plugin_path.c_str())) {
            throw std::runtime_error("The GUI module was loaded before the fixture activation");
        }

        FILETIME activation{};
        GetSystemTimeAsFileTime(&activation);
        const auto plugin = GetModuleHandleW(plugin_path.c_str());
        if (!plugin) throw std::runtime_error("UASIL did not load NFS2015GuiFixture.asi");
        const auto initialization_thread = required_export<InitializationThread>(plugin, initialization_export)();
        if (initialization_thread != GetCurrentThreadId()) {
            throw std::runtime_error("InitializeASI did not run on the fixture activation thread");
        }
        std::printf("UASIL InitializeASI thread %lu\n", initialization_thread);
        std::fflush(stdout);

        const auto run = required_export<Run>(plugin, run_export);
        int exit_code = 1;
        std::jthread render_thread([&] {
            SetThreadDescription(GetCurrentThread(), L"NFS GUI Fixture Render");
            exit_code = run();
        });
        render_thread.join();
        return exit_code;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ASI fixture: %s\n", error.what());
        return 2;
    }
}
