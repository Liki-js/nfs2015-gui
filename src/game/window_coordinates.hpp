#pragma once

#include <Windows.h>

namespace nfs::game {

// Keep client and screen queries in the same DPI awareness as the window
// procedure. Restore the rendering thread's context before leaving Win32.
class WindowCoordinates {
public:
    explicit WindowCoordinates(HWND window) {
        const auto target = GetWindowDpiAwarenessContext(window);
        if (target && !AreDpiAwarenessContextsEqual(target, GetThreadDpiAwarenessContext())) {
            previous_ = SetThreadDpiAwarenessContext(target);
            valid_ = previous_ != nullptr;
        } else {
            valid_ = target != nullptr;
        }
    }

    ~WindowCoordinates() { if (previous_) SetThreadDpiAwarenessContext(previous_); }
    WindowCoordinates(const WindowCoordinates&) = delete;
    WindowCoordinates& operator=(const WindowCoordinates&) = delete;
    [[nodiscard]] bool valid() const noexcept { return valid_; }

private:
    DPI_AWARENESS_CONTEXT previous_{};
    bool valid_{};
};

} // namespace nfs::game
