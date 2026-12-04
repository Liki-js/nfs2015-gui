#include "window_input.hpp"

#include <CommCtrl.h>
#include <windowsx.h>

#include <cstddef>
#include <utility>

namespace nfs::game {
namespace {

using input::Event;
using Kind = input::EventKind;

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
    if (GetKeyState(VK_CONTROL) < 0) result |= input::ctrl;
    if (GetKeyState(VK_SHIFT) < 0) result |= input::shift;
    if (GetKeyState(VK_MENU) < 0) result |= input::alt;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) result |= input::super;
    return result;
}

Event pointer_position(LPARAM position) {
    return {.kind=Kind::move, .x=static_cast<float>(GET_X_LPARAM(position)),
            .y=static_cast<float>(GET_Y_LPARAM(position))};
}

std::optional<Event> client_position(HWND window, POINT position) {
    if (!ScreenToClient(window, &position)) return std::nullopt;
    return Event{.kind=Kind::move, .x=static_cast<float>(position.x), .y=static_cast<float>(position.y)};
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

input::RawKey raw_key_event(HANDLE device, const RAWKEYBOARD& key) noexcept {
    const unsigned code = (key.MakeCode ? key.MakeCode : (0x10000u | key.VKey)) |
        ((key.Flags & (RI_KEY_E0 | RI_KEY_E1)) << 17);
    return {reinterpret_cast<std::uintptr_t>(device), code, key.VKey, (key.Flags & RI_KEY_BREAK) == 0};
}

std::atomic<WindowInput*> WindowInput::pending_{};
std::atomic<WindowInput*> WindowInput::mouse_owner_{};

WindowInput::WindowInput(int menu_key, void* context, void (*notify)(void*) noexcept)
    : attach_message_(RegisterWindowMessageW(L"NFS2015Gui.InstallSubclass")),
      menu_key_(static_cast<WPARAM>(menu_key)), context_(context), notify_(notify) {}

bool WindowInput::publish(HWND window, WindowOperation operation) {
    const std::scoped_lock lock(operation_mutex_);
    if (request_ && (operation.id < request_->operation.id ||
        (operation.id == request_->operation.id && (request_->window != window || request_->operation != operation)))) return false;
    if (const HWND current = window_.load(std::memory_order_relaxed)) {
        if (current != window || window_binding_ != operation.binding) return false;
    }
    if (!request_ || request_->operation != operation) request_ = Request{window, operation};
    return true;
}

bool WindowInput::dispatch(WindowOperation operation) {
    if (!attach_message_) return false;
    HWND window{};
    bool installed{};
    {
        const std::scoped_lock lock(operation_mutex_);
        if (!request_ || request_->operation != operation) return false;
        if (request_->delivery != Delivery::pending) return true;
        window = request_->window;
        const HWND current = window_.load(std::memory_order_relaxed);
        if (current && (current != window || window_binding_ != operation.binding)) return false;
        if (!current) {
            if (operation.action == WindowAction::detach) {
                request_->delivery = Delivery::complete;
                return true;
            }
            if (operation.action != WindowAction::attach) return false;
            DWORD process{};
            const DWORD thread = GetWindowThreadProcessId(window, &process);
            if (!thread || process != GetCurrentProcessId()) return false;
            WindowInput* vacant = nullptr;
            if (!pending_.compare_exchange_strong(vacant, this)) return false;
            window_binding_ = operation.binding;
            window_.store(window, std::memory_order_release);
            attach_hook_handle_ = SetWindowsHookExW(WH_CALLWNDPROC, attach_hook, nullptr, thread);
            if (!attach_hook_handle_) {
                window_.store(nullptr, std::memory_order_release);
                pending_.store(nullptr, std::memory_order_release);
                return false;
            }
        }
        installed = ready_.load(std::memory_order_relaxed);
    }
    const auto action = static_cast<WPARAM>(std::to_underlying(operation.action));
    const auto id = static_cast<LPARAM>(operation.id);
    if (installed) return PostMessageW(window, attach_message_, action, id) != FALSE;
    // The bootstrap hook relies on a sent notification, which can dispatch synchronously.
    return SendNotifyMessageW(window, attach_message_, action, id) != FALSE;
}

bool WindowInput::completed(WindowOperation operation) const {
    const std::scoped_lock lock(operation_mutex_);
    return request_ && request_->operation == operation && request_->delivery == Delivery::complete;
}

bool WindowInput::destroyed(BindingId binding) const {
    return binding && destroyed_binding_.load(std::memory_order_acquire) == binding;
}

void WindowInput::discard_bootstrap(HWND window, BindingId binding) {
    const std::scoped_lock lock(operation_mutex_);
    if (window_.load(std::memory_order_relaxed) != window || window_binding_ != binding ||
        ready_.load(std::memory_order_relaxed) || IsWindow(window) ||
        (request_ && request_->delivery == Delivery::handling)) return;
    if (const auto hook = std::exchange(attach_hook_handle_, nullptr)) UnhookWindowsHookEx(hook);
    pending_.store(nullptr, std::memory_order_release);
    request_.reset();
    window_.store(nullptr, std::memory_order_release);
    window_binding_ = 0;
}

bool WindowInput::authorize(HWND window, WindowOperation operation) {
    const std::scoped_lock lock(operation_mutex_);
    if (window_.load(std::memory_order_relaxed) != window || window_binding_ != operation.binding ||
        !ready_.load(std::memory_order_relaxed) || !request_ || request_->operation != operation ||
        request_->delivery != Delivery::complete || operation.action == WindowAction::detach) return false;
    events_.set_enabled(true);
    return true;
}

void WindowInput::request_close(HWND window, input::Generation generation) {
    if (generation && window_.load(std::memory_order_acquire) == window && ready_.load(std::memory_order_acquire)) {
        PostMessageW(window, attach_message_, close_message, static_cast<LPARAM>(generation));
    }
}

void WindowInput::wants_text(input::Generation generation, bool value) {
    static_cast<void>(commit(generation, [&]() noexcept {
        text_generation_.store(value ? generation : 0, std::memory_order_relaxed);
    }));
}

void WindowInput::take_input(input::InputBatch& batch, input::GeometryRevision observed, bool replace_geometry) {
    if (events_.take(batch, observed, replace_geometry) && replace_geometry) notify_geometry();
}

bool WindowInput::close_for_geometry(input::GeometryRevision observed, input::Generation menu) {
    if (!events_.close_for_geometry(observed, menu)) return false;
    notify_geometry();
    return true;
}

void WindowInput::set_target_available(bool available) {
    if (events_.set_target_available(available)) notify_geometry();
}

void WindowInput::notify_geometry() {
    const auto window = window_.load(std::memory_order_acquire);
    if (window) PostMessageW(window, attach_message_, geometry_message, 0);
}

input::GeometryRevision WindowInput::observe_geometry(HWND window) {
    const auto revision = geometry_revision();
    if (window_geometry_ != revision) {
        window_geometry_ = revision;
        window_geometry_time_ = GetTickCount64();
        if (open()) cancel_interaction(window);
        else finish_close(window);
    }
    return revision;
}

bool WindowInput::stale_pointer(DWORD message_time) const noexcept {
    // MSG.time and GetTickCount64 share the system tick clock. Suppress the
    // transition tick too, since its message ordering cannot be recovered.
    return window_geometry_time_ != 0 && GetTickCount64() - window_geometry_time_ < (1ull << 31) &&
        static_cast<LONG>(message_time - static_cast<DWORD>(window_geometry_time_)) <= 0;
}

LRESULT CALLBACK WindowInput::attach_hook(int code, WPARAM wparam, LPARAM lparam) {
    auto* input = pending_.load(std::memory_order_acquire);
    if (code == HC_ACTION && input) {
        const auto& event = *reinterpret_cast<const CWPSTRUCT*>(lparam);
        if (event.hwnd == input->window_.load(std::memory_order_acquire)) {
            if (event.message == WM_NCDESTROY) input->detach(event.hwnd);
            else if (event.message == input->attach_message_) input->handle_operation(event.hwnd, event.wParam, event.lParam);
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

LRESULT CALLBACK WindowInput::window_proc(HWND window, UINT message, WPARAM wparam,
                                           LPARAM lparam, UINT_PTR, DWORD_PTR ref) {
    auto& input = *reinterpret_cast<WindowInput*>(ref);
    if (input.window_.load(std::memory_order_acquire) != window) return DefSubclassProc(window, message, wparam, lparam);
    if (message == WM_NCDESTROY) {
        input.detach(window);
        return DefSubclassProc(window, message, wparam, lparam);
    }
    return input.process(window, message, wparam, lparam);
}

void WindowInput::handle_operation(HWND window, WPARAM action, LPARAM id) {
    WindowOperation operation{};
    {
        const std::scoped_lock lock(operation_mutex_);
        if (window_.load(std::memory_order_relaxed) != window || !request_ ||
            request_->delivery != Delivery::pending || request_->operation.binding != window_binding_ ||
            request_->operation.id != static_cast<std::uint64_t>(id) ||
            std::to_underlying(request_->operation.action) != action) return;
        request_->delivery = Delivery::handling;
        operation = request_->operation;
    }

    switch (operation.action) {
    case WindowAction::attach:
        if (!SetWindowSubclass(window, window_proc, subclass_id, reinterpret_cast<DWORD_PTR>(this))) {
            const std::scoped_lock lock(operation_mutex_);
            if (request_ && request_->operation == operation) request_->delivery = Delivery::pending;
            return;
        }
        focused_ = GetFocus() == window;
        minimized_ = IsIconic(window) != FALSE;
        refresh_raw_devices(window);
        remember_unobserved_keys(window);
        break;
    case WindowAction::cancel:
        pass_through(window);
        break;
    case WindowAction::detach:
        detach(window, operation);
        return;
    }

    {
        const std::scoped_lock lock(operation_mutex_);
        if (window_.load(std::memory_order_relaxed) != window || window_binding_ != operation.binding) return;
        if (operation.action == WindowAction::attach) {
            ready_.store(true, std::memory_order_release);
            if (const auto hook = std::exchange(attach_hook_handle_, nullptr)) UnhookWindowsHookEx(hook);
            pending_.store(nullptr, std::memory_order_release);
        }
        if (request_ && request_->operation == operation) request_->delivery = Delivery::complete;
    }
    if (notify_) notify_(context_);
}

void WindowInput::detach(HWND window, std::optional<WindowOperation> operation) {
    bool installed{};
    {
        const std::scoped_lock lock(operation_mutex_);
        if (window_.load(std::memory_order_relaxed) != window) return;
        installed = ready_.exchange(false);
        revoke();
    }
    close_menu(window);
    router_.lose_focus();
    unobserved_keys_.fill(0);
    raw_mouse_ = raw_keyboard_ = false;
    routing_ = false;
    if (installed) RemoveWindowSubclass(window, window_proc, subclass_id);
    {
        const std::scoped_lock lock(operation_mutex_);
        if (window_.load(std::memory_order_relaxed) != window) return;
        if (const auto hook = std::exchange(attach_hook_handle_, nullptr)) {
            UnhookWindowsHookEx(hook);
            pending_.store(nullptr, std::memory_order_release);
        }
        if (!operation) destroyed_binding_.store(window_binding_, std::memory_order_release);
        if (request_ && request_->operation == operation) request_->delivery = Delivery::complete;
        window_.store(nullptr, std::memory_order_release);
        window_binding_ = 0;
    }
    if (notify_) notify_(context_);
}

void WindowInput::pass_through(HWND window) {
    if (!routing_) return;
    routing_ = false;
    close_menu(window);
    router_.pass_through();
}

LRESULT WindowInput::process(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_SIZE || message == WM_DPICHANGED || message == WM_DISPLAYCHANGE) {
        events_.geometry_changed();
    }
    const auto geometry = observe_geometry(window);
    if (message == attach_message_) {
        if (wparam == close_message) {
            if (events_.close_if_current(static_cast<input::Generation>(lparam))) finish_close(window);
        } else if (wparam != geometry_message) handle_operation(window, wparam, lparam);
        return 0;
    }

    if (!enabled()) {
        pass_through(window);
        if (message == WM_INPUT) process_raw_input(window, wparam, lparam, false, geometry);
        if ((message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN || message == WM_SYSKEYUP) &&
            wparam < 256) {
            router_.legacy_key({.slot=key_slot(wparam, lparam), .down=message == WM_KEYDOWN || message == WM_SYSKEYDOWN},
                               false, false);
        }
        if (message == WM_KILLFOCUS) {
            router_.lose_focus();
            unobserved_keys_.fill(0);
            raw_mouse_ = raw_keyboard_ = false;
        } else if (message == WM_SETFOCUS) {
            refresh_raw_devices(window);
            remember_unobserved_keys(window);
        } else {
            process_mouse(window, message, wparam, lparam, geometry);
        }
        return DefSubclassProc(window, message, wparam, lparam);
    }
    if (!routing_) {
        routing_ = true;
        focused_ = GetFocus() == window;
        minimized_ = IsIconic(window) != FALSE;
        refresh_raw_devices(window);
    }

    switch (message) {
    case WM_SETFOCUS: {
        focused_ = true;
        push(window, geometry, {.kind=Kind::focus, .pressed=true});
        const LRESULT result = DefSubclassProc(window, message, wparam, lparam);
        refresh_raw_devices(window);
        remember_unobserved_keys(window);
        return result;
    }
    case WM_KILLFOCUS:
        focused_ = false;
        close_menu(window);
        router_.lose_focus();
        unobserved_keys_.fill(0);
        raw_mouse_ = raw_keyboard_ = false;
        push(window, geometry, {Kind::focus});
        break;
    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED) {
            minimized_ = true;
            close_menu(window);
        } else if (wparam == SIZE_RESTORED || wparam == SIZE_MAXIMIZED) minimized_ = false;
        break;
    case WM_CANCELMODE:
        close_menu(window);
        break;
    case WM_CAPTURECHANGED:
        if ((owns_capture_ || router_.menu_button_held()) && reinterpret_cast<HWND>(lparam) != window) {
            owns_capture_ = false;
            close_menu(window);
        }
        break;
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        if (process_key(window, message, wparam, lparam, geometry)) return 0;
        break;
    case WM_CHAR: case WM_IME_CHAR:
        if (open() && wparam > 0 && wparam <= 0xffff) {
            // TranslateMessage can post text after the corresponding key
            // was cancelled. IME text need not have an originating scan code.
            const auto key = message == WM_CHAR ? MapVirtualKeyW((lparam >> 16) & 0xff, MAPVK_VSC_TO_VK) : 0;
            if (!key || !router_.cancelled_key(key_slot(key, lparam))) {
                push(window, geometry, {Kind::text, static_cast<unsigned>(wparam)});
            }
            if (enabled()) return 0;
        }
        break;
    case WM_INPUT:
        // RIM_INPUT cleanup belongs to dispatch of this message. Doing it in
        // WH_GETMESSAGE can interfere with neighboring raw keyboard messages.
        if (process_raw_input(window, wparam, lparam, true, geometry)) {
            return DefWindowProcW(window, message, wparam, lparam);
        }
        break;
    default:
        if (process_mouse(window, message, wparam, lparam, geometry)) {
            return message >= WM_XBUTTONDOWN && message <= WM_XBUTTONDBLCLK ? TRUE : 0;
        }
        break;
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

bool WindowInput::process_key(HWND window, UINT message, WPARAM key, LPARAM state, input::GeometryRevision geometry) {
    if (key >= 256) return false;
    const auto generation = menu_session();
    const bool system = key == VK_MENU || (state & alt_context) != 0;
    const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    const bool repeat = (state & previously_down) != 0;
    const input::LegacyKey event{
        .slot=key_slot(key, state), .down=down, .repeat=repeat, .system=system,
        .toggle=down && !repeat && key == menu_key_ && focused_ && !minimized_ && !system && modifiers() == 0,
        .center=key == VK_HOME && text_generation_.load(std::memory_order_relaxed) != generation,
    };
    const auto route = router_.legacy_key(event, generation != 0, enabled());
    switch (route.action) {
    case input::KeyAction::toggle: toggle(window, geometry); break;
    case input::KeyAction::center: push(window, geometry, {Kind::center}); break;
    case input::KeyAction::menu:
        push(window, geometry, {.kind=Kind::key, .value=static_cast<unsigned>(key), .modifiers=gui_modifiers(),
                      .pressed=down, .key_flags=static_cast<std::uint32_t>(state)});
        break;
    case input::KeyAction::none:
        if (generation && is_modifier(key)) push(window, geometry, {.kind=Kind::key, .modifiers=gui_modifiers()});
        break;
    }
    if (enabled()) return route.consume;
    pass_through(window);
    router_.legacy_key(event, false, false);
    return false;
}

unsigned WindowInput::gui_modifiers() const {
    unsigned result = modifiers();
    if (router_.cancelled_key(VK_CONTROL) || router_.cancelled_key(VK_CONTROL + 256)) result &= ~input::ctrl;
    if (router_.cancelled_key(VK_SHIFT) || router_.cancelled_key(VK_RSHIFT)) result &= ~input::shift;
    if (router_.cancelled_key(VK_MENU) || router_.cancelled_key(VK_MENU + 256)) result &= ~input::alt;
    if (router_.cancelled_key(VK_LWIN + 256) || router_.cancelled_key(VK_RWIN + 256) ||
        router_.cancelled_key(VK_LWIN) || router_.cancelled_key(VK_RWIN)) result &= ~input::super;
    return result;
}

bool WindowInput::process_mouse(HWND window, UINT message, WPARAM wparam, LPARAM position,
                               input::GeometryRevision geometry, bool stale) {
    const bool overlay = open();
    if (message == WM_MOUSEMOVE) {
        if (overlay && !stale) push(window, geometry, pointer_position(position));
        return overlay && enabled();
    }
    if (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL) {
        if (!overlay) return false;
        if (stale) return enabled();
        const float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / WHEEL_DELTA;
        pointer_events(window, geometry, {}, client_position(window, {GET_X_LPARAM(position), GET_Y_LPARAM(position)}),
            Event{.kind=Kind::wheel, .x=message == WM_MOUSEHWHEEL ? -delta : 0.0f,
                  .y=message == WM_MOUSEWHEEL ? delta : 0.0f});
        return enabled();
    }
    const int index = mouse_button(message, wparam);
    if (index < 0) return false;
    const bool down = message != WM_LBUTTONUP && message != WM_RBUTTONUP &&
                      message != WM_MBUTTONUP && message != WM_XBUTTONUP;
    const unsigned bit = 1u << index;
    const input::PointerPacket packet{.down=down ? bit : 0u, .up=down ? 0u : bit};
    const auto route = router_.pointer(packet, overlay);
    if (overlay && route.consume && !stale) pointer_events(window, geometry, route, pointer_position(position));
    if (enabled()) return route.consume;
    if (routing_) {
        pass_through(window);
        router_.pointer(packet, false);
    }
    return false;
}

void WindowInput::pointer_events(HWND window, input::GeometryRevision geometry,
                                 input::PointerRoute route, std::optional<Event> position,
                                 std::optional<Event> wheel) {
    std::array<Event, 2 + 2 * input::mouse_button_count> packet;
    std::size_t count = 0;
    if (position) packet[count++] = *position;
    for (unsigned index = 0; index < input::mouse_button_count; ++index) {
        const unsigned bit = 1u << index;
        if (route.menu_down & bit) packet[count++] = {.kind=Kind::button, .value=index, .pressed=true};
        if (route.menu_up & bit) packet[count++] = {.kind=Kind::button, .value=index};
    }
    if (wheel) packet[count++] = *wheel;
    if (route.menu_down || route.menu_up) native_buttons_.store(true, std::memory_order_relaxed);
    push(window, geometry, std::span{packet.data(), count});

    // The packet may have overflowed and cancelled the just-routed press.
    if (route.menu_down || route.menu_up) {
        if (!router_.menu_button_held()) release_capture(window);
        else if (!owns_capture_ && !GetCapture() && open()) {
            SetCapture(window);
            owns_capture_ = GetCapture() == window;
            if (!open() || !router_.menu_button_held()) release_capture(window);
        }
    }
}

void WindowInput::release_capture(HWND window) {
    if (std::exchange(owns_capture_, false) && GetCapture() == window) ReleaseCapture();
}

void WindowInput::refresh_raw_devices(HWND window) {
    raw_mouse_ = raw_keyboard_ = false;
    std::array<RAWINPUTDEVICE, 32> devices{};
    UINT count = static_cast<UINT>(devices.size());
    const UINT registered = GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE));
    if (registered == static_cast<UINT>(-1)) return;
    for (UINT i = 0; i < registered; ++i) {
        const auto& device = devices[i];
        if (device.usUsagePage != 1 || (device.hwndTarget && device.hwndTarget != window)) continue;
        const bool no_legacy = (device.dwFlags & RIDEV_NOLEGACY) == RIDEV_NOLEGACY;
        if (device.usUsage == 2 && no_legacy) raw_mouse_ = true;
        if (device.usUsage == 6 && !no_legacy) raw_keyboard_ = true;
    }
}

void WindowInput::remember_unobserved_keys(HWND window) {
    if (!raw_keyboard_) return;
    std::array<BYTE, 256> held{};
    GetKeyboardState(held.data());
    const bool foreground = GetForegroundWindow() == window;
    for (unsigned key = 1; key < held.size(); ++key) {
        if ((held[key] & 0x80) || (foreground && GetAsyncKeyState(static_cast<int>(key)) < 0)) {
            unobserved_keys_[key] = 0x80;
        }
    }
}

void WindowInput::start_mouse(HWND window) {
    native_buttons_.store(false, std::memory_order_relaxed);
    refresh_raw_devices(window);
    held_at_open_.fill(0);
    if (raw_keyboard_ && GetKeyboardState(held_at_open_.data())) router_.exclude_tracked_keys(held_at_open_);
    mouse_owner_.store(this, std::memory_order_release);
    // Some game loops consume mouse messages before DispatchMessage. This hook
    // observes only our game window's message thread while the menu is open.
    mouse_hook_ = SetWindowsHookExW(WH_GETMESSAGE, mouse_hook, nullptr, GetCurrentThreadId());
    if (!mouse_hook_) mouse_owner_.store(nullptr, std::memory_order_release);
}

LRESULT CALLBACK WindowInput::mouse_hook(int code, WPARAM wparam, LPARAM lparam) {
    auto* input = mouse_owner_.load(std::memory_order_acquire);
    if (code == HC_ACTION && wparam == PM_REMOVE && input) {
        auto& message = *reinterpret_cast<MSG*>(lparam);
        const HWND window = input->window_.load(std::memory_order_acquire);
        if (window && message.hwnd == window) {
            const auto geometry = input->observe_geometry(window);
            if (!input->enabled()) {
                input->pass_through(window);
            } else if (input->process_mouse(window, message.message, message.wParam, message.lParam, geometry,
                                            input->stale_pointer(message.time))) {
                message.message = WM_NULL;
                message.wParam = 0;
                message.lParam = 0;
            }
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

bool WindowInput::process_raw_input(HWND window, WPARAM source, LPARAM handle, bool interactive,
                                    input::GeometryRevision geometry) {
    const bool overlay = interactive && open();
    if ((!raw_keyboard_ && !raw_mouse_) ||
        GET_RAWINPUT_CODE_WPARAM(source) != RIM_INPUT) return false;

    RAWINPUT raw{};
    UINT size = sizeof(raw);
    const DWORD error = GetLastError();
    const UINT bytes = GetRawInputData(reinterpret_cast<HRAWINPUT>(handle), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER));
    SetLastError(error);
    if (bytes == static_cast<UINT>(-1)) return false;
    if (raw.header.dwType == RIM_TYPEKEYBOARD && raw_keyboard_ &&
        bytes >= offsetof(RAWINPUT, data) + sizeof(RAWKEYBOARD)) {
        const auto& key = raw.data.keyboard;
        const bool system = key.VKey == VK_MENU || key.Message == WM_SYSKEYDOWN || key.Message == WM_SYSKEYUP ||
            GetKeyState(VK_MENU) < 0;
        const bool shortcut = interactive && key.VKey == menu_key_ && focused_ && !system &&
            enabled() && modifiers() == 0;
        if (key.VKey >= held_at_open_.size()) return false;
        // The VK snapshot cannot identify the device that owns an unobserved
        // press. A tracked make on a different device cannot disprove it.
        const bool held_at_open = (unobserved_keys_[key.VKey] & 0x80) != 0 ||
            (overlay && (held_at_open_[key.VKey] & 0x80) != 0);
        const auto event = raw_key_event(raw.header.hDevice, key);
        const bool consumed = router_.raw_key(event, overlay, shortcut, system, held_at_open);
        if (interactive && !enabled()) {
            pass_through(window);
            router_.raw_key(event, false, false, system, false);
            return false;
        }
        return consumed;
    }
    return raw.header.dwType == RIM_TYPEMOUSE && raw_mouse_ &&
        bytes >= offsetof(RAWINPUT, data) + sizeof(RAWMOUSE) &&
        process_raw_mouse(window, raw.header.hDevice, raw.data.mouse, overlay, geometry);
}

bool WindowInput::process_raw_mouse(HWND window, HANDLE device, const RAWMOUSE& mouse, bool overlay,
                                    input::GeometryRevision geometry) {
    input::PointerPacket packet{.device=reinterpret_cast<std::uintptr_t>(device), .raw=true};
    if (mouse.usButtonFlags) {
        for (unsigned index = 0; index < input::mouse_button_count; ++index) {
            if (mouse.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_DOWN << (2 * index))) packet.down |= 1u << index;
            if (mouse.usButtonFlags & (RI_MOUSE_LEFT_BUTTON_UP << (2 * index))) packet.up |= 1u << index;
        }
    }
    const auto route = router_.pointer(packet, overlay);
    if (overlay && (route.consume || route.menu_up) && !stale_pointer(static_cast<DWORD>(GetMessageTime()))) {
        std::optional<Event> wheel;
        if (route.consume && (mouse.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL))) {
            const float delta = static_cast<float>(static_cast<SHORT>(mouse.usButtonData)) / WHEEL_DELTA;
            wheel = Event{.kind=Kind::wheel, .x=mouse.usButtonFlags & RI_MOUSE_HWHEEL ? -delta : 0.0f,
                          .y=mouse.usButtonFlags & RI_MOUSE_WHEEL ? delta : 0.0f};
        }
        const DWORD position = GetMessagePos();
        pointer_events(window, geometry, route,
                       client_position(window, {GET_X_LPARAM(position), GET_Y_LPARAM(position)}), wheel);
    }
    if (enabled()) return route.consume;
    if (routing_) {
        pass_through(window);
        router_.pointer(packet, false);
    }
    return false;
}

void WindowInput::toggle(HWND window, input::GeometryRevision geometry) {
    if (open()) {
        close_menu(window);
        return;
    }
    start_mouse(window);
    events_.set_open(true);
    if (!open()) {
        pass_through(window);
        return;
    }
    push(window, geometry, {.kind=Kind::focus, .pressed=true});
    POINT point{};
    if (GetCursorPos(&point)) {
        if (const auto position = client_position(window, point)) push(window, geometry, *position);
    }
}

void WindowInput::close_menu(HWND window) {
    events_.set_open(false);
    finish_close(window);
}

void WindowInput::finish_close(HWND window) {
    cancel_interaction(window);
    if (mouse_hook_) {
        UnhookWindowsHookEx(mouse_hook_);
        mouse_hook_ = nullptr;
        mouse_owner_.store(nullptr, std::memory_order_release);
    }
}

void WindowInput::cancel_interaction(HWND window) {
    router_.cancel_menu();
    release_capture(window);
}

void WindowInput::push(HWND window, input::GeometryRevision geometry, std::span<const Event> packet) {
    if (!events_.push(packet, geometry) && observe_geometry(window) == geometry) cancel_interaction(window);
}

} // namespace nfs::game
