#include "input.hpp"

#include "gui/gui.hpp"

#include <imgui_impl_win32.h>
#include <windowsx.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace nfs::win32 {
namespace {

void queue_button_position(UINT message, LPARAM client_position) {
    const bool client_button = (message >= WM_LBUTTONDOWN && message <= WM_MBUTTONDBLCLK) ||
                               (message >= WM_XBUTTONDOWN && message <= WM_XBUTTONDBLCLK);
    if (!client_button) return;

    // A release can carry the final position with no preceding WM_MOUSEMOVE.
    // Keep the mouse/pen/touch classification used by the Win32 ImGui backend.
    const auto source_tag = static_cast<unsigned long>(GetMessageExtraInfo()) & 0xffffff80ul;
    auto& io = ImGui::GetIO();
    io.AddMouseSourceEvent(source_tag == 0xff515700ul ? ImGuiMouseSource_Pen :
                           source_tag == 0xff515780ul ? ImGuiMouseSource_TouchScreen : ImGuiMouseSource_Mouse);
    io.AddMousePosEvent(static_cast<float>(GET_X_LPARAM(client_position)),
                        static_cast<float>(GET_Y_LPARAM(client_position)));
}

} // namespace

void Input::ready(HWND window) {
    ready_ = true;
    focused_ = GetFocus() == window;
}

void Input::close(HWND window) {
    gui_.set_visible(false);
    release(window);
}

void Input::release(HWND window) {
    auto& io = ImGui::GetIO();
    io.ClearEventsQueue();
    io.ClearInputKeys();
    io.ClearInputMouse();
    gui_.cancel_input();
    if (GetCapture() == window) {
        releasing_capture_ = true;
        ReleaseCapture();
        releasing_capture_ = false;
    }
    ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow);
    if (focused_) SetCursor(LoadCursorW(nullptr, IDC_ARROW));
}

std::optional<LRESULT> Input::process(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                      bool handle_local_hotkey) {
    if (!ready_) return std::nullopt;
    if (message == WM_SETFOCUS) {
        focused_ = true;
        ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam);
        return std::nullopt;
    }
    const bool lost_capture = message == WM_CAPTURECHANGED && !releasing_capture_ &&
                              lparam != reinterpret_cast<LPARAM>(window);
    if (message == WM_KILLFOCUS || message == WM_CANCELMODE || lost_capture) {
        if (message == WM_KILLFOCUS) {
            focused_ = false;
            consuming_hotkey_ = false;
        }
        release(window);
        ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam);
        return std::nullopt;
    }
    const bool key_down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    const bool key_up = message == WM_KEYUP || message == WM_SYSKEYUP;
    if ((key_down || key_up) && focused_ && (lparam & (1L << 29)) == 0) {
        const bool initial_down = key_down && (lparam & (1L << 30)) == 0;
        if (handle_local_hotkey && wparam == static_cast<WPARAM>(gui_.settings().menu_key)) {
            if (initial_down) {
                consuming_hotkey_ = GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_CONTROL) >= 0;
                if (consuming_hotkey_) {
                    if (gui_.visible()) close(window);
                    else gui_.set_visible(true);
                }
            }
            if (consuming_hotkey_) {
                if (key_up) consuming_hotkey_ = false;
                return 0;
            }
        }
        if (wparam == VK_HOME && gui_.visible() && !ImGui::GetIO().WantTextInput) {
            if (initial_down) gui_.center();
            return 0;
        }
    }
    if (gui_.visible() && (focused_ || message == WM_INPUTLANGCHANGE ||
                          message == WM_MOUSELEAVE || message == WM_NCMOUSELEAVE)) {
        queue_button_position(message, lparam);
        // The backend releases capture synchronously on the last button-up.
        const bool button_up = message == WM_LBUTTONUP || message == WM_RBUTTONUP ||
                               message == WM_MBUTTONUP || message == WM_XBUTTONUP;
        if (button_up) releasing_capture_ = true;
        const LRESULT result = ImGui_ImplWin32_WndProcHandler(window, message, wparam, lparam);
        if (button_up) releasing_capture_ = false;
        if (result != 0) return result;
    }
    return std::nullopt;
}

} // namespace nfs::win32
