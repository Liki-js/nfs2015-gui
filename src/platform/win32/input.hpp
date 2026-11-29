#pragma once

#include <Windows.h>

#include <optional>

namespace nfs::gui { class Gui; }

namespace nfs::win32 {

class Input {
public:
    explicit Input(gui::Gui& gui) : gui_(gui) {}
    void ready(HWND window);
    void close(HWND window);
    std::optional<LRESULT> process(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                   bool handle_local_hotkey = true);

private:
    void release(HWND window);
    gui::Gui& gui_;
    bool ready_{};
    bool focused_{};
    bool releasing_capture_{};
    bool consuming_hotkey_{};
};

} // namespace nfs::win32
