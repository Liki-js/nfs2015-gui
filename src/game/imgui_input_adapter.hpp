#pragma once

#include "input_queue.hpp"
#include "input_validity.hpp"

#include <Windows.h>

struct ImGuiIO;
struct ImGuiContext;
struct ImGuiPlatformIO;
namespace nfs::gui { class Gui; }

namespace nfs::game {

class WindowInput;

struct InputFrame {
    WindowInput& source;
    input::Generation generation;

    [[nodiscard]] gui::InputValidity validity() const noexcept;
    [[nodiscard]] bool open() const;
};

// Owned by the render thread, including pointer sampling and ImGui state.
class ImGuiInputAdapter {
public:
    [[nodiscard]] InputFrame read(WindowInput& source);
    void apply(const InputFrame& frame, ImGuiIO& io, gui::Gui& gui, HWND window, const RECT& client);
    void cancel(ImGuiIO& io, gui::Gui& gui);

private:
    void sample_mouse(ImGuiIO& io, HWND window, const RECT& client, float scale_x, float scale_y,
                      bool sample_position, bool native_buttons);

    input::InputBatch batch_;
    input::Generation applied_generation_{};
    unsigned sampled_buttons_{};
    unsigned previously_held_{};
    bool sampling_mouse_{};
};

// Guards native clipboard requests, including those from ImGui's text editor.
// The accepted command is delivered after leaving the input queue lock.
class ClipboardCommit {
public:
    explicit ClipboardCommit(gui::InputValidity input) noexcept;
    ~ClipboardCommit();
    ClipboardCommit(const ClipboardCommit&) = delete;
    ClipboardCommit& operator=(const ClipboardCommit&) = delete;

private:
    static void set(ImGuiContext* context, const char* text);

    static thread_local ClipboardCommit* active_;
    ImGuiPlatformIO& platform_;
    void (*original_)(ImGuiContext*, const char*);
    gui::InputValidity input_;
};

} // namespace nfs::game
