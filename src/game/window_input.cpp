#include "game/window_input.hpp"

#include "gui/gui.hpp"

#include <CommCtrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <utility>

// Use the same native key mapping as the Win32 backend, without calling its
// WndProc handler from the game's separate window thread.
ImGuiKey ImGui_ImplWin32_KeyEventToImGuiKey(WPARAM key, LPARAM state);

namespace nfs::game {
namespace {

constexpr unsigned ctrl = 1, shift = 2, alt = 4, super = 8;
constexpr LPARAM extended_key = LPARAM{1} << 24;
constexpr LPARAM alt_context = LPARAM{1} << 29;
constexpr LPARAM previously_down = LPARAM{1} << 30;

std::size_t key_slot(WPARAM key, LPARAM state) {
    if (key == VK_SHIFT && ((state >> 16) & 0xff) == MapVirtualKeyW(VK_RSHIFT, MAPVK_VK_TO_VSC)) {
        return VK_RSHIFT;
    }
    // Win32 uses one virtual key for both Ctrl keys and for Enter / keypad Enter.
    return static_cast<std::size_t>(key) + (state & extended_key ? 256 : 0);
}

bool is_modifier(WPARAM key) {
    return key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU || key == VK_LWIN || key == VK_RWIN;
}

unsigned modifiers() {
    unsigned result = 0;
    if (GetKeyState(VK_CONTROL) < 0) result |= ctrl;
    if (GetKeyState(VK_SHIFT) < 0) result |= shift;
    if (GetKeyState(VK_MENU) < 0) result |= alt;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) result |= super;
    return result;
}

void clear_input(ImGuiIO& io, gui::Gui& gui) {
    io.ClearEventsQueue();
    io.ClearInputKeys();
    io.ClearInputMouse();
    gui.cancel_input();
}

int mouse_button(UINT message, WPARAM wparam) {
    switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK: return 0;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: return 1;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK: return 2;
    case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK:
        return GET_XBUTTON_WPARAM(wparam) == XBUTTON1 ? 3 : 4;
    default: return -1;
    }
}

} // namespace

std::atomic<WindowInput*> WindowInput::pending_{};
std::atomic<WindowInput*> WindowInput::mouse_owner_{};

WindowInput::WindowInput(int menu_key)
    : attach_message_(RegisterWindowMessageW(L"NFS2015Gui.InstallSubclass")),
      menu_key_(static_cast<WPARAM>(menu_key)) {}

bool WindowInput::attach(HWND window) {
    if (!attach_message_) return false;
    if (const HWND current = window_.load(std::memory_order_acquire)) {
        if (current == window) return true;
        return SendNotifyMessageW(current, attach_message_, detach_message, 0) != FALSE;
    }
    DWORD process{};
    const DWORD thread = GetWindowThreadProcessId(window, &process);
    if (!thread || process != GetCurrentProcessId()) return false;

    WindowInput* vacant = nullptr;
    if (!pending_.compare_exchange_strong(vacant, this)) return false;
    window_.store(window, std::memory_order_release);
    const HHOOK hook = SetWindowsHookExW(WH_CALLWNDPROC, attach_hook, nullptr, thread);
    hook_.store(hook, std::memory_order_release);
    if (hook && SendNotifyMessageW(window, attach_message_, install_message, 0)) return true;

    if (hook) UnhookWindowsHookEx(hook);
    hook_.store(nullptr, std::memory_order_release);
    window_.store(nullptr, std::memory_order_release);
    pending_.store(nullptr, std::memory_order_release);
    return false;
}

void WindowInput::enable(bool value) {
    if (enabled_.exchange(value) == value || value) return;
    if (const HWND window = window_.load(std::memory_order_acquire)) {
        SendNotifyMessageW(window, attach_message_, cancel_message, 0);
    }
}

void WindowInput::request_close(HWND window, UINT_PTR session) {
    if (session && ready(window)) PostMessageW(window, attach_message_, close_message, static_cast<LPARAM>(session));
}

LRESULT CALLBACK WindowInput::attach_hook(int code, WPARAM wparam, LPARAM lparam) {
    auto* input = pending_.load(std::memory_order_acquire);
    if (code == HC_ACTION && input) {
        const auto& event = *reinterpret_cast<const CWPSTRUCT*>(lparam);
        if (event.hwnd == input->window_.load(std::memory_order_acquire) &&
            ((event.message == input->attach_message_ && event.wParam == install_message) ||
             event.message == WM_NCDESTROY)) {
            if (const auto hook = input->hook_.exchange(nullptr)) UnhookWindowsHookEx(hook);
            pending_.store(nullptr, std::memory_order_release);
            if (event.message == input->attach_message_ &&
                SetWindowSubclass(event.hwnd, window_proc, subclass_id, reinterpret_cast<DWORD_PTR>(input))) {
                input->focused_ = GetFocus() == event.hwnd;
                input->refresh_raw_devices(event.hwnd);
                input->ready_.store(true, std::memory_order_release);
            } else {
                input->window_.store(nullptr, std::memory_order_release);
            }
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

LRESULT CALLBACK WindowInput::window_proc(HWND window, UINT message, WPARAM wparam,
                                           LPARAM lparam, UINT_PTR, DWORD_PTR ref) {
    auto& input = *reinterpret_cast<WindowInput*>(ref);
    if (message == WM_NCDESTROY) {
        input.detach(window);
        return DefSubclassProc(window, message, wparam, lparam);
    }
    if (message == input.attach_message_ && wparam == detach_message) {
        input.detach(window);
        return 0;
    }
    return input.process(window, message, wparam, lparam);
}

void WindowInput::detach(HWND window) {
    ready_.store(false, std::memory_order_release);
    close_menu(window);
    key_owners_.fill(KeyOwner::none);
    raw_keys_.clear();
    raw_keyboard_ = false;
    RemoveWindowSubclass(window, window_proc, subclass_id);
    window_.store(nullptr, std::memory_order_release);
}

LRESULT WindowInput::process(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == attach_message_) {
        if (wparam == cancel_message && !enabled_.load(std::memory_order_acquire)) {
            close_menu(window);
        } else if (wparam == close_message && lparam && static_cast<UINT_PTR>(lparam) == menu_session()) {
            close_menu(window);
        }
        return 0;
    }

    switch (message) {
    case WM_SETFOCUS: {
        focused_ = true;
        push({Kind::focus, 0, 0, true});
        const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
        refresh_raw_devices(window);
        return result;
    }
    case WM_KILLFOCUS:
        focused_ = false;
        close_menu(window);
        key_owners_.fill(KeyOwner::none);
        raw_keys_.clear();
        raw_keyboard_ = false;
        push({Kind::focus});
        break;
    case WM_CANCELMODE:
        close_menu(window);
        break;
    case WM_CAPTURECHANGED:
        if ((owns_capture_ || held_buttons_) && reinterpret_cast<HWND>(lparam) != window) {
            owns_capture_ = false;
            close_menu(window);
        }
        break;
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        if (process_key(window, message, wparam, lparam)) return 0;
        break;
    case WM_CHAR: case WM_IME_CHAR:
        if (open() && wparam > 0 && wparam <= 0xffff) {
            push({Kind::text, static_cast<unsigned>(wparam)});
            return 0;
        }
        break;
    case WM_INPUT:
        // RIM_INPUT cleanup belongs to dispatch of this message. Doing it in
        // WH_GETMESSAGE can interfere with neighboring raw keyboard messages.
        if (process_raw_input(window, wparam, lparam)) return DefWindowProcW(window, message, wparam, lparam);
        break;
    default:
        if (process_mouse(window, message, wparam, lparam)) {
            return message >= WM_XBUTTONDOWN && message <= WM_XBUTTONDBLCLK ? TRUE : 0;
        }
        break;
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

bool WindowInput::process_key(HWND window, UINT message, WPARAM key, LPARAM state) {
    if (key >= 256) return false;
    auto& pressed_by = key_owners_[key_slot(key, state)];
    const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    const bool overlay = open();
    const bool system = key == VK_MENU || (state & alt_context) != 0;
    if (down && pressed_by == KeyOwner::none) {
        // A repeat may be the first message seen after attaching or regaining focus.
        if (state & previously_down) {
            pressed_by = KeyOwner::game;
        } else if (key == menu_key_ && focused_ && !system &&
                   enabled_.load(std::memory_order_acquire) && modifiers() == 0) {
            pressed_by = KeyOwner::shortcut;
            toggle(window);
        } else if (overlay && !system) {
            if (key == VK_HOME && !wants_text_.load(std::memory_order_relaxed)) {
                pressed_by = KeyOwner::shortcut;
                push({Kind::center});
            } else {
                pressed_by = KeyOwner::menu;
            }
        } else {
            pressed_by = KeyOwner::game;
        }
    }

    const KeyOwner owner = down ? pressed_by : std::exchange(pressed_by, KeyOwner::none);
    if (owner == KeyOwner::menu && overlay) {
        const ImGuiKey mapped = ImGui_ImplWin32_KeyEventToImGuiKey(key, state);
        push({Kind::key, static_cast<unsigned>(mapped), modifiers(), down});
    } else if (overlay && is_modifier(key)) {
        push({Kind::key, ImGuiKey_None, modifiers()});
    }

    // Keep the release with the consumer of the first press. In particular, a
    // duplicate down while the menu is open cannot take a release from the game.
    if (owner == KeyOwner::game) return down && overlay && !system;
    return owner != KeyOwner::none;
}

bool WindowInput::process_mouse(HWND window, UINT message, WPARAM wparam, LPARAM client_position) {
    if (!open()) return false;
    if (message == WM_MOUSEMOVE) {
        position(client_position);
        return true;
    }
    if (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL) {
        POINT point{GET_X_LPARAM(client_position), GET_Y_LPARAM(client_position)};
        if (ScreenToClient(window, &point)) {
            push({.kind=Kind::move, .x=static_cast<float>(point.x), .y=static_cast<float>(point.y)});
        }
        const float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        push({.kind=Kind::wheel, .x=message == WM_MOUSEHWHEEL ? -delta : 0.0f,
              .y=message == WM_MOUSEWHEEL ? delta : 0.0f});
        return true;
    }
    const int index = mouse_button(message, wparam);
    if (index < 0) return false;
    const bool down = message != WM_LBUTTONUP && message != WM_RBUTTONUP &&
                      message != WM_MBUTTONUP && message != WM_XBUTTONUP;
    if (!down && (held_buttons_ & (1u << index)) == 0) return false;
    position(client_position);
    button(window, static_cast<unsigned>(index), down);
    return true;
}

void WindowInput::button(HWND window, unsigned index, bool down) {
    const unsigned bit = 1u << index;
    if (down == ((held_buttons_ & bit) != 0)) return;
    native_buttons_.store(true, std::memory_order_relaxed);
    if (down) {
        if (!held_buttons_ && !GetCapture()) {
            SetCapture(window);
            owns_capture_ = GetCapture() == window;
        }
        held_buttons_ |= bit;
    } else {
        held_buttons_ &= ~bit;
        if (!held_buttons_ && owns_capture_) {
            owns_capture_ = false;
            if (GetCapture() == window) ReleaseCapture();
        }
    }
    push({Kind::button, index, 0, down});
}

void WindowInput::refresh_raw_devices(HWND window) {
    raw_mouse_ = nullptr;
    raw_keyboard_ = false;
    std::array<RAWINPUTDEVICE, 32> devices{};
    UINT count = static_cast<UINT>(devices.size());
    const UINT registered = GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE));
    if (registered == static_cast<UINT>(-1)) return;
    for (UINT i = 0; i < registered; ++i) {
        const auto& device = devices[i];
        if (device.usUsagePage != 1 || (device.hwndTarget && device.hwndTarget != window)) continue;
        const bool no_legacy = (device.dwFlags & RIDEV_NOLEGACY) == RIDEV_NOLEGACY;
        if (device.usUsage == 2 && no_legacy) raw_mouse_ = window;
        if (device.usUsage == 6 && !no_legacy) raw_keyboard_ = true;
    }
}

void WindowInput::start_mouse(HWND window) {
    native_buttons_.store(false, std::memory_order_relaxed);
    refresh_raw_devices(window);
    held_at_open_.fill(0);
    if (raw_keyboard_ && GetKeyboardState(held_at_open_.data())) raw_keys_.exclude_tracked_keys(held_at_open_);
    mouse_owner_.store(this, std::memory_order_release);
    // Some game loops consume mouse messages before DispatchMessage. This hook
    // observes only our game window's message thread while the menu is open.
    mouse_hook_ = SetWindowsHookExW(WH_GETMESSAGE, mouse_hook, nullptr, GetCurrentThreadId());
    if (!mouse_hook_) mouse_owner_.store(nullptr, std::memory_order_release);
}

LRESULT CALLBACK WindowInput::mouse_hook(int code, WPARAM wparam, LPARAM lparam) {
    auto* input = mouse_owner_.load(std::memory_order_acquire);
    if (code == HC_ACTION && wparam == PM_REMOVE && input && input->open()) {
        auto& message = *reinterpret_cast<MSG*>(lparam);
        const HWND window = input->window_.load(std::memory_order_acquire);
        if (window && message.hwnd == window &&
            input->process_mouse(window, message.message, message.wParam, message.lParam)) {
            message.message = WM_NULL;
            message.wParam = 0;
            message.lParam = 0;
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

bool WindowInput::process_raw_input(HWND window, WPARAM source, LPARAM handle) {
    const bool overlay = open();
    if ((!raw_keyboard_ && (!overlay || raw_mouse_ != window)) ||
        GET_RAWINPUT_CODE_WPARAM(source) != RIM_INPUT) return false;

    RAWINPUT input{};
    UINT size = sizeof(input);
    const DWORD error = GetLastError();
    const UINT bytes = GetRawInputData(reinterpret_cast<HRAWINPUT>(handle), RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER));
    SetLastError(error);
    if (bytes == static_cast<UINT>(-1)) return false;
    if (input.header.dwType == RIM_TYPEKEYBOARD && raw_keyboard_ &&
        bytes >= offsetof(RAWINPUT, data) + sizeof(RAWKEYBOARD)) {
        const auto& key = input.data.keyboard;
        const bool system = key.VKey == VK_MENU || key.Message == WM_SYSKEYDOWN || key.Message == WM_SYSKEYUP ||
            GetKeyState(VK_MENU) < 0;
        const bool shortcut = key.VKey == menu_key_ && focused_ && !system &&
            enabled_.load(std::memory_order_acquire) && modifiers() == 0;
        if (key.VKey >= held_at_open_.size()) return false;
        const bool held_at_open = overlay && (held_at_open_[key.VKey] & 0x80) != 0;
        return raw_keys_.consume(input.header.hDevice, key, overlay, shortcut, system, held_at_open);
    }
    return input.header.dwType == RIM_TYPEMOUSE && overlay && raw_mouse_ == window &&
        bytes >= offsetof(RAWINPUT, data) + sizeof(RAWMOUSE) && process_raw_mouse(window, input.data.mouse);
}

bool WindowInput::process_raw_mouse(HWND window, const RAWMOUSE& mouse) {
    // Preserve the release if the game received its matching press before the menu opened.
    for (unsigned index = 0; index < 5; ++index) {
        if ((mouse.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_UP << (2 * index))) &&
            (held_buttons_ & (1u << index)) == 0) return false;
    }
    const DWORD position = GetMessagePos();
    POINT point{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
    if (ScreenToClient(window, &point)) {
        push({.kind=Kind::move, .x=static_cast<float>(point.x), .y=static_cast<float>(point.y)});
    }
    for (unsigned index = 0; index < 5; ++index) {
        if (mouse.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_DOWN << (2 * index))) button(window, index, true);
        if (mouse.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_UP << (2 * index))) button(window, index, false);
    }
    if (mouse.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) {
        const float delta = static_cast<float>(static_cast<SHORT>(mouse.usButtonData)) / WHEEL_DELTA;
        push({.kind=Kind::wheel, .x=mouse.usButtonFlags & RI_MOUSE_HWHEEL ? -delta : 0.0f,
              .y=mouse.usButtonFlags & RI_MOUSE_WHEEL ? delta : 0.0f});
    }
    return true;
}

void WindowInput::toggle(HWND window) {
    const auto state = menu_state_.load(std::memory_order_relaxed);
    if (state & 1u) {
        close_menu(window);
        return;
    }
    POINT point{};
    if (GetCursorPos(&point) && ScreenToClient(window, &point)) {
        push({.kind=Kind::move, .x=static_cast<float>(point.x), .y=static_cast<float>(point.y)});
    }
    start_mouse(window);
    menu_state_.store(state + 1, std::memory_order_release);
}

void WindowInput::close_menu(HWND window) {
    const auto state = menu_state_.load(std::memory_order_relaxed);
    if (state & 1u) menu_state_.store(state + 1, std::memory_order_release);
    cancel(window);
}

void WindowInput::cancel(HWND window) {
    {
        const std::scoped_lock lock(events_mutex_);
        events_[0] = {Kind::reset};
        event_count_ = 1;
    }
    held_buttons_ = 0;
    if (owns_capture_) {
        owns_capture_ = false;
        if (GetCapture() == window) ReleaseCapture();
    }
    if (mouse_hook_) {
        UnhookWindowsHookEx(mouse_hook_);
        mouse_hook_ = nullptr;
        mouse_owner_.store(nullptr, std::memory_order_release);
    }
    raw_mouse_ = nullptr;
    wants_text_.store(false, std::memory_order_relaxed);
}

void WindowInput::position(LPARAM client_position) {
    push({.kind=Kind::move, .x=static_cast<float>(GET_X_LPARAM(client_position)),
          .y=static_cast<float>(GET_Y_LPARAM(client_position))});
}

void WindowInput::push(Event event) {
    const std::scoped_lock lock(events_mutex_);
    if (event.kind == Kind::move && event_count_ && events_[event_count_ - 1].kind == Kind::move) {
        events_[event_count_ - 1] = event;
        return;
    }
    if (event_count_ == events_.size()) {
        // Drop the backlog as a unit so a discarded key-up cannot leave ImGui stuck.
        events_[0] = {Kind::reset};
        event_count_ = 1;
    }
    events_[event_count_++] = event;
}

void WindowInput::apply(ImGuiIO& io, gui::Gui& gui, HWND window, const RECT& client) {
    const float scale_x = io.DisplaySize.x / static_cast<float>(client.right);
    const float scale_y = io.DisplaySize.y / static_cast<float>(client.bottom);
    std::array<Event, queue_capacity> events;
    std::size_t count{};
    {
        const std::scoped_lock lock(events_mutex_);
        count = event_count_;
        std::copy_n(events_.begin(), count, events.begin());
        event_count_ = 0;
    }
    bool native_pointer_action = false;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& event = events[i];
        switch (event.kind) {
        case Kind::reset:
            clear_input(io, gui);
            sampling_mouse_ = false;
            sampled_buttons_ = previously_held_ = 0;
            native_pointer_action = false;
            break;
        case Kind::focus: io.AddFocusEvent(event.pressed); break;
        case Kind::move: io.AddMousePosEvent(event.x * scale_x, event.y * scale_y); break;
        case Kind::button:
            sampled_buttons_ &= ~(1u << event.value);
            io.AddMouseButtonEvent(static_cast<int>(event.value), event.pressed);
            native_pointer_action = true;
            break;
        case Kind::wheel:
            io.AddMouseWheelEvent(event.x, event.y);
            native_pointer_action = true;
            break;
        case Kind::key:
            io.AddKeyEvent(ImGuiMod_Ctrl, (event.modifiers & ctrl) != 0);
            io.AddKeyEvent(ImGuiMod_Shift, (event.modifiers & shift) != 0);
            io.AddKeyEvent(ImGuiMod_Alt, (event.modifiers & alt) != 0);
            io.AddKeyEvent(ImGuiMod_Super, (event.modifiers & super) != 0);
            if (event.value != ImGuiKey_None) io.AddKeyEvent(static_cast<ImGuiKey>(event.value), event.pressed);
            break;
        case Kind::text: io.AddInputCharacterUTF16(static_cast<ImWchar16>(event.value)); break;
        case Kind::center: gui.center(); break;
        }
    }
    io.MouseDrawCursor = false;
    if (open() && GetForegroundWindow() == window) {
        // Native clicks and wheel events retain their own positions. Hover
        // still follows the OS pointer if the game stops delivering moves.
        sample_mouse(io, window, client, scale_x, scale_y, !native_pointer_action);
    }
}

void WindowInput::sample_mouse(ImGuiIO& io, HWND window, const RECT& client, float scale_x, float scale_y,
                               bool sample_position) {
    POINT screen{};
    if (!GetCursorPos(&screen)) return;
    POINT point = screen;
    if (!ScreenToClient(window, &point)) return;
    const HWND hit = PtInRect(&client, point) ? WindowFromPoint(screen) : nullptr;
    const bool over_client = hit && (hit == window || GetAncestor(hit, GA_ROOT) == window);
    const bool using_native_buttons = native_buttons_.load(std::memory_order_relaxed);
    const auto update_position = [&] {
        const bool dragging = std::ranges::any_of(io.MouseDown, [](bool down) { return down; });
        if (over_client || sampled_buttons_ || dragging) {
            io.AddMousePosEvent(static_cast<float>(point.x) * scale_x, static_cast<float>(point.y) * scale_y);
        } else {
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        }
    };
    if (sample_position) update_position();
    CURSORINFO cursor{sizeof(cursor)};
    io.MouseDrawCursor = over_client && (!GetCursorInfo(&cursor) || !cursor.hCursor || (cursor.flags & CURSOR_SHOWING) == 0);
    if (using_native_buttons && !sampled_buttons_) return;

    // A game using a polled input API may have no mouse messages to dispatch.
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
    const unsigned allowed = over_client && !using_native_buttons ? ~0u : sampled_buttons_;
    const unsigned next = physical & ~previously_held_ & allowed;
    if (!sample_position && next != sampled_buttons_) update_position();
    for (unsigned index = 0; index < std::size(buttons); ++index) {
        const unsigned bit = 1u << index;
        if ((next ^ sampled_buttons_) & bit) io.AddMouseButtonEvent(static_cast<int>(index), (next & bit) != 0);
    }
    sampled_buttons_ = next;
}

} // namespace nfs::game
