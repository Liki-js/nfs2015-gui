#include "imgui_input_adapter.hpp"

#include "gui.hpp"
#include "window_coordinates.hpp"
#include "window_input.hpp"

#include <algorithm>
#include <cassert>
#include <cfloat>

// Reuse the backend's key mapping on the render thread without its WndProc handler.
ImGuiKey ImGui_ImplWin32_KeyEventToImGuiKey(WPARAM key, LPARAM state);

namespace nfs::game {

thread_local ClipboardCommit* ClipboardCommit::active_{};

ClipboardCommit::ClipboardCommit(gui::InputValidity input) noexcept
    : platform_(ImGui::GetPlatformIO()), original_(platform_.Platform_SetClipboardTextFn),
      input_(input) {
    assert(!active_); // Runtime renders one frame per thread, including during callbacks.
    active_ = this;
    if (original_) platform_.Platform_SetClipboardTextFn = set;
}

ClipboardCommit::~ClipboardCommit() {
    platform_.Platform_SetClipboardTextFn = original_;
    active_ = nullptr;
}

void ClipboardCommit::set(ImGuiContext* context, const char* text) {
    auto& action = *active_;
    const char* accepted{};
    if (action.input_.commit([&]() noexcept { accepted = text; })) {
        action.original_(context, accepted);
    }
}

gui::InputValidity InputFrame::validity() const noexcept {
    return {
        this,
        [](const void* context) noexcept {
            const auto& frame = *static_cast<const InputFrame*>(context);
            return frame.source.current(frame.generation);
        },
        [](const void* context, void* data, gui::InputValidity::Mutation mutation) noexcept {
            const auto& frame = *static_cast<const InputFrame*>(context);
            return frame.source.commit(frame.generation, [=]() noexcept { mutation(data); });
        }
    };
}

bool InputFrame::open() const {
    return input::InputQueue::open(generation) && source.current(generation);
}

InputFrame ImGuiInputAdapter::read(WindowInput& source, input::GeometryRevision observed, bool new_geometry) {
    source.take_input(batch_, observed, new_geometry);
    return {source, batch_.generation, batch_.geometry};
}

void ImGuiInputAdapter::cancel(ImGuiIO& io, gui::Gui& gui) {
    io.ClearEventsQueue();
    io.ClearInputKeys();
    io.ClearInputMouse();
    io.MouseDrawCursor = false;
    gui.cancel_input();
    sampling_mouse_ = false;
    pointer_in_output_ = false;
    sampled_buttons_ = previously_held_ = native_held_ = 0;
}

void ImGuiInputAdapter::apply(const InputFrame& frame, ImGuiIO& io, gui::Gui& gui, HWND window,
                             const gui::OutputGeometry& geometry) {
    if (frame.generation != batch_.generation || !frame.source.current(frame.generation)) {
        cancel(io, gui);
        return;
    }
    if (applied_generation_ != frame.generation) {
        cancel(io, gui);
        applied_generation_ = frame.generation;
    }

    bool native_pointer_action = false;
    using enum input::EventKind;
    for (std::size_t i = 0; i < batch_.count; ++i) {
        const auto& event = batch_.events[i];
        switch (event.kind) {
        case focus: io.AddFocusEvent(event.pressed); break;
        case move: {
            const gui::Point client{event.x, event.y};
            pointer_in_output_ = geometry.contains(client);
            const auto mapped = geometry.to_layout(client);
            if (pointer_in_output_ || native_held_ || sampled_buttons_) io.AddMousePosEvent(mapped.x, mapped.y);
            else io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            break;
        }
        case button: {
            const unsigned bit = 1u << event.value;
            const bool had_down = ((sampled_buttons_ | native_held_) & bit) != 0;
            sampled_buttons_ &= ~bit;
            native_held_ &= ~bit;
            if ((event.pressed && pointer_in_output_) || had_down) {
                if (event.pressed) native_held_ |= bit;
                io.AddMouseButtonEvent(static_cast<int>(event.value), event.pressed);
            }
            native_pointer_action = true;
            break;
        }
        case wheel:
            if (pointer_in_output_) io.AddMouseWheelEvent(event.x, event.y);
            native_pointer_action = true;
            break;
        case key: {
            io.AddKeyEvent(ImGuiMod_Ctrl, (event.modifiers & input::ctrl) != 0);
            io.AddKeyEvent(ImGuiMod_Shift, (event.modifiers & input::shift) != 0);
            io.AddKeyEvent(ImGuiMod_Alt, (event.modifiers & input::alt) != 0);
            io.AddKeyEvent(ImGuiMod_Super, (event.modifiers & input::super) != 0);
            const auto mapped = ImGui_ImplWin32_KeyEventToImGuiKey(event.value, event.key_flags);
            if (mapped != ImGuiKey_None) io.AddKeyEvent(mapped, event.pressed);
            break;
        }
        case text: io.AddInputCharacterUTF16(static_cast<ImWchar16>(event.value)); break;
        case center: gui.center(frame.validity()); break;
        }
    }
    batch_.count = 0;
    io.MouseDrawCursor = false;
    if (window && frame.open() && GetForegroundWindow() == window) {
        // Native clicks and wheel events retain their own positions.
        sample_mouse(io, window, geometry, !native_pointer_action, frame.source.native_buttons());
    }
    if (!frame.source.current(frame.generation)) cancel(io, gui);
}

void ImGuiInputAdapter::sample_mouse(ImGuiIO& io, HWND window, const gui::OutputGeometry& geometry,
                                    bool sample_position, bool native_buttons) {
    POINT screen{};
    POINT point{};
    HWND hit{};
    {
        const WindowCoordinates coordinates{window};
        if (!coordinates.valid() || !GetCursorPos(&screen)) return;
        point = screen;
        if (!ScreenToClient(window, &point)) return;
        if (geometry.contains({static_cast<float>(point.x), static_cast<float>(point.y)})) hit = WindowFromPoint(screen);
    }
    const gui::Point client{static_cast<float>(point.x), static_cast<float>(point.y)};
    const bool over_client = hit && (hit == window || GetAncestor(hit, GA_ROOT) == window);
    const auto update_position = [&] {
        const bool dragging = std::ranges::any_of(io.MouseDown, [](bool down) { return down; });
        if (over_client || sampled_buttons_ || dragging) {
            const auto mapped = geometry.to_layout(client);
            io.AddMousePosEvent(mapped.x, mapped.y);
        } else {
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        }
    };
    if (sample_position) {
        pointer_in_output_ = over_client;
        update_position();
    }
    CURSORINFO cursor{sizeof(cursor)};
    io.MouseDrawCursor = over_client && (!GetCursorInfo(&cursor) || !cursor.hCursor || (cursor.flags & CURSOR_SHOWING) == 0);
    if (native_buttons && !sampled_buttons_) return;

    // Seed held buttons after a reset so a stationary physical press cannot
    // start a new gesture. The native message path has its own press owners.
    const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    const int buttons[] = {swapped ? VK_RBUTTON : VK_LBUTTON, swapped ? VK_LBUTTON : VK_RBUTTON,
                           VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
    unsigned physical = 0;
    for (unsigned index = 0; index < std::size(buttons); ++index) {
        if (GetAsyncKeyState(buttons[index]) < 0) physical |= 1u << index;
    }
    if (!sampling_mouse_) {
        previously_held_ = physical;
        sampling_mouse_ = true;
    }
    previously_held_ &= physical;
    const unsigned allowed = over_client && !native_buttons ? ~0u : sampled_buttons_;
    const unsigned next = physical & ~previously_held_ & allowed;
    if (!sample_position && next != sampled_buttons_) update_position();
    for (unsigned index = 0; index < std::size(buttons); ++index) {
        const unsigned bit = 1u << index;
        if ((next ^ sampled_buttons_) & bit) io.AddMouseButtonEvent(static_cast<int>(index), (next & bit) != 0);
    }
    sampled_buttons_ = next;
}

} // namespace nfs::game
