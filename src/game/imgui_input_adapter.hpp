#pragma once

#include "input_queue.hpp"
#include "input_validity.hpp"
#include "geometry.hpp"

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
    input::GeometryRevision geometry;

    [[nodiscard]] gui::InputValidity validity() const noexcept;
    [[nodiscard]] bool open() const;
};

// Owned by the render thread, including pointer sampling and ImGui state.
class ImGuiInputAdapter {
public:
    [[nodiscard]] InputFrame read(WindowInput& source, input::GeometryRevision observed, bool new_geometry);
    void apply(const InputFrame& frame, ImGuiIO& io, gui::Gui& gui, HWND window, const gui::OutputGeometry& geometry);
    void cancel(ImGuiIO& io, gui::Gui& gui);

private:
    void sample_mouse(ImGuiIO& io, HWND window, const gui::OutputGeometry& geometry,
                      bool sample_position, bool native_buttons);

    input::InputBatch batch_;
    input::Generation applied_generation_{};
    unsigned sampled_buttons_{};
    unsigned native_held_{};
    unsigned previously_held_{};
    bool sampling_mouse_{};
    bool pointer_in_output_{};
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
