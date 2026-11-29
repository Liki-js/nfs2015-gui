#pragma once

#include <Windows.h>

#include <filesystem>
#include <memory>
#include <optional>

namespace nfs::overlay {

struct WindowGeometry {
    RECT client{};
    RECT frame{};
    RECT window{};

    [[nodiscard]] unsigned width() const { return static_cast<unsigned>(client.right - client.left); }
    [[nodiscard]] unsigned height() const { return static_cast<unsigned>(client.bottom - client.top); }
};

// Coordinates of the target client area in a frame provided by Windows Graphics Capture.
std::optional<RECT> client_crop(const WindowGeometry& geometry, long frame_width, long frame_height);
std::optional<WindowGeometry> measure_window(HWND window);

class Target {
public:
    static Target find_game();
    // The verification fixture uses the same HWND and process lifetime path.
    explicit Target(HWND window);

    [[nodiscard]] bool alive() const;
    [[nodiscard]] HWND window();
    [[nodiscard]] const std::filesystem::path& executable() const { return executable_; }

private:
    struct HandleCloser {
        void operator()(void* handle) const noexcept { if (handle) CloseHandle(handle); }
    };
    using Handle = std::unique_ptr<void, HandleCloser>;
    Target(DWORD pid, HWND window);
    [[nodiscard]] HWND find_window() const;

    Handle process_;
    DWORD pid_{};
    HWND window_{};
    std::filesystem::path executable_;
};

} // namespace nfs::overlay
