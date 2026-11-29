#include "fixture_api.hpp"

#include <atomic>
#include <cstdio>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command, int show);

namespace {

constinit std::atomic<DWORD> initialization_thread{};

} // namespace

extern "C" __declspec(dllexport) void InitializeASI() noexcept {
    initialization_thread.store(GetCurrentThreadId(), std::memory_order_release);
}

extern "C" __declspec(dllexport) DWORD WINAPI GuiFixtureInitializationThread() noexcept {
    return initialization_thread.load(std::memory_order_acquire);
}

extern "C" __declspec(dllexport) int WINAPI RunGuiFixture() noexcept {
    const auto initialized_on = GuiFixtureInitializationThread();
    const auto render_thread = GetCurrentThreadId();
    if (!initialized_on || initialized_on == render_thread) {
        std::fputs("The GUI fixture requires completed ASI initialization on a different thread.\n", stderr);
        return 2;
    }
    std::printf("GUI window and render thread %lu\n", render_thread);
    std::fflush(stdout);
    // The module owns the whole Test Host so ImGui state and C++ objects stay in one binary.
    return wWinMain(GetModuleHandleW(nullptr), nullptr, GetCommandLineW(), SW_SHOWNORMAL);
}
