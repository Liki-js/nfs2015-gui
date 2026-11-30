#include "window_input.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {

using namespace nfs::game;

constexpr LPARAM extended = LPARAM{1} << 24;
constexpr LPARAM alt_down = LPARAM{1} << 29;
constexpr LPARAM previous_down = LPARAM{1} << 30;
constexpr LPARAM released = previous_down | (LPARAM{1} << 31);

void require(bool passed, const char* reason) {
    if (!passed) throw std::runtime_error(reason);
}

struct GameKeys {
    struct State {
        bool down{};
        unsigned presses{};
        unsigned releases{};
    };
    std::array<State, 256> legacy{}, extended_keys{};
    unsigned moves{}, mouse_presses{}, mouse_releases{}, text{}, raw_packets{};
    State& at(WPARAM key, LPARAM flags) {
        return (flags & extended ? extended_keys : legacy)[key];
    }
};

LRESULT CALLBACK game_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* info = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(info->lpCreateParams));
    }
    auto* keys = reinterpret_cast<GameKeys*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (keys && wparam < 256) {
        if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
            auto& key = keys->at(wparam, lparam);
            key.down = true;
            ++key.presses;
            return 0;
        }
        if (message == WM_KEYUP || message == WM_SYSKEYUP) {
            auto& key = keys->at(wparam, lparam);
            key.down = false;
            ++key.releases;
            return 0;
        }
    }
    if (keys) {
        switch (message) {
        case WM_MOUSEMOVE: ++keys->moves; break;
        case WM_LBUTTONDOWN: ++keys->mouse_presses; break;
        case WM_LBUTTONUP: ++keys->mouse_releases; break;
        case WM_CHAR: ++keys->text; break;
        case WM_INPUT: ++keys->raw_packets; break;
        }
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

struct GameWindow {
    explicit GameWindow(GameKeys& keys, HWND parent = HWND_MESSAGE)
        : hwnd(CreateWindowExW(0, L"NfsGuiInputTest", L"", 0, 0, 0, 32, 32,
                               parent, nullptr, GetModuleHandleW(nullptr), &keys)) {
        require(hwnd, "Could not create Win32 input test window");
    }
    ~GameWindow() { if (hwnd) DestroyWindow(hwnd); }
    HWND hwnd;
};

void attach_input(WindowInput& input, HWND window, WindowOperation operation = {1, 1, WindowAction::attach}) {
    require(!input.authorize(window, operation), "A missing attachment was authorized");
    require(input.publish(window, operation) && input.dispatch(operation) && input.completed(operation) &&
            input.authorize(window, operation), "Could not attach the Win32 input handler");
}

void keyboard_routes(bool queued) {
    nfs::game::WindowInput input(VK_INSERT);
    GameKeys keys;
    const GameWindow game(keys);
    attach_input(input, game.hwnd);
    SendMessageW(game.hwnd, WM_SETFOCUS, 0, 0);
    const auto key = [&](UINT message, WPARAM value, LPARAM flags = 0) {
        if (queued) {
            require(PostMessageW(game.hwnd, message, value, flags | 1) != FALSE, "Could not post key message");
            MSG pending{};
            while (PeekMessageW(&pending, game.hwnd, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) {
                DispatchMessageW(&pending);
            }
        } else {
            SendMessageW(game.hwnd, message, value, flags | 1);
        }
    };
    const auto toggle = [&] {
        key(WM_KEYDOWN, VK_INSERT);
        key(WM_KEYDOWN, VK_INSERT, previous_down);
        key(WM_KEYUP, VK_INSERT, released);
    };

    key(WM_KEYDOWN, 'W');
    toggle();
    require(input.open() && keys.legacy['W'].down, "Opening GUI lost the pre-existing game press");
    key(WM_KEYDOWN, 'W', previous_down);
    key(WM_KEYUP, 'W', released);
    require(!keys.legacy['W'].down && keys.legacy['W'].presses == 1 && keys.legacy['W'].releases == 1,
        "Releasing a game key inside the GUI left it held in the game");
    key(WM_KEYDOWN, 'W');
    key(WM_KEYUP, 'W', released);
    require(keys.legacy['W'].presses == 1 && keys.legacy['W'].releases == 1,
        "A fresh key press inside the GUI leaked to the game");
    toggle();
    require(!input.open() && !keys.legacy['W'].down, "Closing GUI left the game key held");

    key(WM_KEYDOWN, 'W');
    toggle();
    // A second down from a forwarded or translated input path may lose the repeat bit.
    key(WM_KEYDOWN, 'W');
    key(WM_KEYUP, 'W', released);
    require(!keys.legacy['W'].down, "A duplicate down gave the GUI ownership of the game's release");
    toggle();

    key(WM_KEYDOWN, 'A');
    toggle();
    toggle();
    require(keys.legacy['A'].down, "A still-held gameplay key lost its owner when the GUI closed");
    key(WM_KEYUP, 'A', released);
    require(!keys.legacy['A'].down && keys.legacy['A'].releases == 1,
        "Key held across both menu toggles lost its release");

    key(WM_KEYDOWN, VK_CONTROL);
    toggle();
    key(WM_KEYDOWN, VK_CONTROL, extended);
    key(WM_KEYUP, VK_CONTROL, released);
    require(!keys.legacy[VK_CONTROL].down && keys.extended_keys[VK_CONTROL].presses == 0,
        "Right Ctrl captured by GUI masked the game's left Ctrl release");
    toggle();
    key(WM_KEYUP, VK_CONTROL, released | extended);
    require(keys.extended_keys[VK_CONTROL].releases == 0, "GUI-owned key release leaked out after closing");

    toggle();
    key(WM_KEYDOWN, 'W');
    toggle();
    key(WM_KEYDOWN, 'W', previous_down);
    key(WM_KEYUP, 'W', released);
    require(!keys.legacy['W'].down && keys.legacy['W'].presses == 2 && keys.legacy['W'].releases == 2,
        "A GUI-owned press leaked to the game after closing");
    key(WM_KEYDOWN, 'W');
    key(WM_KEYUP, 'W', released);
    require(keys.legacy['W'].presses == 3 && keys.legacy['W'].releases == 3,
        "The next real press was suppressed after closing the GUI");

    toggle();
    key(WM_SYSKEYDOWN, VK_F4, alt_down);
    key(WM_SYSKEYUP, VK_F4, released | alt_down);
    require(keys.legacy[VK_F4].presses == 1 && keys.legacy[VK_F4].releases == 1, "Alt+F4 was trapped by the GUI");
    require(keys.legacy[VK_INSERT].presses == 0 && keys.legacy[VK_INSERT].releases == 0,
        "The menu hotkey leaked to the game");

    key(WM_KEYDOWN, 'D');
    SendMessageW(game.hwnd, WM_KILLFOCUS, 0, 0);
    require(!input.open(), "Losing focus kept the GUI's input capture active");
    SendMessageW(game.hwnd, WM_SETFOCUS, 0, 0);
    key(WM_KEYDOWN, 'D');
    key(WM_KEYUP, 'D', released);
    require(keys.legacy['D'].presses == 1 && keys.legacy['D'].releases == 1,
        "After regaining focus the game did not receive a fresh key pair");
}

void mouse_close_routes() {
    nfs::game::WindowInput input(VK_INSERT);
    GameKeys keys;
    const GameWindow game(keys);
    attach_input(input, game.hwnd);
    SendMessageW(game.hwnd, WM_SETFOCUS, 0, 0);
    const auto toggle = [&] {
        SendMessageW(game.hwnd, WM_KEYDOWN, VK_INSERT, 1);
        SendMessageW(game.hwnd, WM_KEYUP, VK_INSERT, released | 1);
    };
    const auto dispatch_posted = [&] {
        MSG message{};
        require(PeekMessageW(&message, game.hwnd, 0, 0, PM_REMOVE) != FALSE, "The window received no close request");
        do {
            DispatchMessageW(&message);
        } while (PeekMessageW(&message, game.hwnd, 0, 0, PM_REMOVE));
    };

    SendMessageW(game.hwnd, WM_KEYDOWN, 'W', 1);
    toggle();
    const auto first = input.menu_session();
    require(first != 0, "Insert did not open the initial menu");
    input.request_close(game.hwnd, first);
    toggle();
    toggle();
    const auto second = input.menu_session();
    require(second != 0 && second != first, "Reopening did not start a new menu session");
    dispatch_posted();
    require(input.menu_session() == second, "A delayed mouse close affected a reopened menu");

    SendMessageW(game.hwnd, WM_KEYDOWN, 'A', 1);
    std::thread requester([&] {
        input.request_close(game.hwnd, second);
        input.request_close(game.hwnd, second);
    });
    requester.join();
    require(input.open(), "The render thread directly changed window-owned capture");
    dispatch_posted();
    require(!input.open(), "The active menu did not close, or a duplicate close reopened it");
    SendMessageW(game.hwnd, WM_KEYUP, 'W', released | 1);
    SendMessageW(game.hwnd, WM_KEYUP, 'A', released | 1);
    require(!keys.legacy['W'].down && keys.legacy['W'].releases == 1 && keys.legacy['A'].releases == 0,
            "Mouse close changed the routing of a held gameplay or menu key");
    toggle();
    require(input.open(), "Insert could not reopen the menu after mouse close");
}

void window_operations_and_disabled_input() {
    WindowInput input(VK_INSERT);
    GameKeys keys;
    const GameWindow game(keys, nullptr);
    RuntimeLifecycle lifecycle;
    using enum RuntimeState;
    require(lifecycle.transition(binding, 1), "Could not start the window binding");
    const auto generation = lifecycle.binding();
    const auto attach = lifecycle.request(generation, WindowAction::attach).value();
    require(input.publish(game.hwnd, attach) && input.dispatch(attach) && input.completed(attach) &&
            lifecycle.confirm(attach) && lifecycle.transition(ready, 2) && input.authorize(game.hwnd, attach),
            "The window did not complete attachment");
    const UINT message = RegisterWindowMessageW(L"NFS2015Gui.InstallSubclass");
    const auto key = [&](UINT msg, WPARAM value, LPARAM flags = 0) {
        SendMessageW(game.hwnd, msg, value, flags | 1);
    };
    const auto open = [&] {
        SendMessageW(game.hwnd, WM_SETFOCUS, 0, 0);
        key(WM_KEYDOWN, VK_INSERT);
        key(WM_KEYUP, VK_INSERT, released);
        require(input.open(), "Insert did not open the menu in Ready");
    };
    const auto suspend = [&](RuntimeTime now) {
        require(lifecycle.transition(suspended, now), "Could not suspend the window binding");
        input.revoke();
        const auto operation = lifecycle.request(generation, WindowAction::cancel).value();
        require(input.publish(game.hwnd, operation) && input.dispatch(operation), "Could not queue window cancellation");
        return operation;
    };

    open();
    const auto a = suspend(3);
    require(!input.completed(a) && !input.authorize(game.hwnd, a), "A posted request was treated as completed");
    MSG queued{};
    require(PeekMessageW(&queued, game.hwnd, message, message, PM_REMOVE), "Cancel A was not queued");
    DispatchMessageW(&queued);
    require(input.completed(a) && lifecycle.confirm(a) && lifecycle.transition(ready, 4) && input.authorize(game.hwnd, a),
            "Cancel A did not permit the first resume");

    key(WM_KEYDOWN, 'W');
    open();
    key(WM_KEYDOWN, 'A');
    SendMessageW(game.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(3, 3));
    require(keys.legacy['W'].presses == 1 && keys.legacy['A'].presses == 0 && keys.mouse_presses == 0 &&
            GetCapture() == game.hwnd, "The precondition did not exercise menu-owned keys and capture");

    const auto b = suspend(5);
    SendMessageW(game.hwnd, message, static_cast<WPARAM>(WindowAction::cancel), static_cast<LPARAM>(a.id));
    require(!input.completed(b) && !input.completed(a) && !input.authorize(game.hwnd, b),
            "A delayed operation A satisfied the pending cancellation B");
    require(lifecycle.transition(disabled, lifecycle.deadline()), "Missing ACK did not enter Disabled");
    const auto cleanup = lifecycle.retire_window(generation);
    require(input.publish(game.hwnd, cleanup), "Could not invalidate cancellation B in Disabled");
    // Deliberately drop the release notification. Input must work before any ACK is delivered.
    const unsigned moves_before = keys.moves;
    require(PostMessageW(game.hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(5, 5)) != FALSE &&
            PeekMessageW(&queued, game.hwnd, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_REMOVE) && queued.message == WM_MOUSEMOVE,
            "The mouse hook consumed a move in Disabled without an ACK");
    DispatchMessageW(&queued);
    require(GetCapture() != game.hwnd && keys.moves == moves_before + 1 && !input.completed(cleanup),
            "The first window dispatch did not pass the mouse through and release capture");
    key(WM_KEYDOWN, 'A', previous_down);
    key(WM_KEYUP, 'A', released);
    key(WM_KEYUP, 'W', released);
    key(WM_KEYDOWN, VK_INSERT);
    key(WM_KEYUP, VK_INSERT, released);
    SendMessageW(game.hwnd, WM_LBUTTONUP, 0, MAKELPARAM(5, 5));
    SendMessageW(game.hwnd, WM_CHAR, 'A', 1);
    SendMessageW(game.hwnd, WM_INPUT, RIM_INPUT, 0);
    require(keys.legacy['A'].presses == 1 && keys.legacy['A'].releases == 1 && keys.legacy['W'].releases == 1 &&
            !keys.legacy['W'].down && keys.legacy[VK_INSERT].presses == 1 && !input.open() &&
            keys.mouse_releases == 1 && keys.text == 1 && keys.raw_packets == 1 && !input.completed(cleanup),
            "Disabled filtered gameplay events before window cleanup completed");
}

void destroyed_window_rebind() {
    WindowInput input(VK_INSERT);
    GameKeys keys;
    HWND retired{};
    {
        const GameWindow first(keys);
        retired = first.hwnd;
        attach_input(input, retired);
        input.revoke();
        const WindowOperation cancel{1, 2, WindowAction::cancel};
        require(input.publish(retired, cancel) && input.dispatch(cancel) && !input.completed(cancel),
                "The window had no pending cancellation before destruction");
    }
    require(input.destroyed(1) && !input.authorize(retired, {1, 2, WindowAction::cancel}),
            "Window destruction did not retire its operation and capture gate");
    const WindowOperation unreachable{2, 3, WindowAction::attach};
    require(input.publish(retired, unreachable) && !input.dispatch(unreachable),
            "A destroyed window accepted an attachment");
    const GameWindow next(keys);
    attach_input(input, next.hwnd, {3, 4, WindowAction::attach});
    require(!input.completed(unreachable) && !input.dispatch(unreachable), "An old attachment survived the new window");
}

void raw_keyboard_routes() {
    nfs::game::RawKeyboard input;
    int first_keyboard{}, second_keyboard{};
    const auto packet = [&](HANDLE device, USHORT key, USHORT scan, USHORT flags, bool open,
                            bool shortcut = false, bool system = false, bool held_at_open = false) {
        RAWKEYBOARD raw{};
        raw.MakeCode = scan;
        raw.Flags = flags;
        raw.VKey = key;
        return input.consume(device, raw, open, shortcut, system, held_at_open);
    };

    constexpr USHORT w = 0x11;
    constexpr USHORT a = 0x1e;
    require(!packet(&first_keyboard, 'W', w, 0, false), "Raw gameplay press was captured while closed");
    std::array<BYTE, 256> held{};
    held['W'] = held['A'] = 0x80;
    input.exclude_tracked_keys(held);
    require(held['W'] == 0 && held['A'] == 0x80, "The focus snapshot lost which makes were unobserved");
    require(packet(&first_keyboard, 'W', w, 0, true), "Raw gameplay repeat leaked into the open menu");
    require(packet(&second_keyboard, 'W', w, 0, true),
        "New press from another keyboard leaked to the game");
    require(!packet(&first_keyboard, 'W', w, RI_KEY_BREAK, true),
        "The other keyboard swallowed the original gameplay release");
    require(packet(&second_keyboard, 'W', w, RI_KEY_BREAK, false),
        "Raw menu-held key was released into the game after closing");

    require(packet(&first_keyboard, 'A', a, 0, true), "Raw key-down bypassed GUI capture");
    require(packet(&first_keyboard, 'A', a, 0, false), "Raw menu-key repeat leaked after closing");
    require(packet(&first_keyboard, 'A', a, RI_KEY_BREAK, false), "Raw menu-key break leaked after closing");
    require(!packet(&first_keyboard, 'A', a, 0, false) &&
            !packet(&first_keyboard, 'A', a, RI_KEY_BREAK, false), "The next gameplay press did not recover");

    require(packet(&second_keyboard, 'A', a, 0, true, false, false, true) &&
            packet(&first_keyboard, 'A', a, 0, true, false, false, true),
        "Autorepeat of a previously held key was not filtered");
    require(!packet(&first_keyboard, 'A', a, RI_KEY_BREAK, true),
        "A key held before attaching lost its raw release");
    require(!packet(&second_keyboard, 'A', a, RI_KEY_BREAK, false),
        "An ambiguous held-at-open snapshot swallowed a possible gameplay release");

    constexpr USHORT insert = 0x52;
    require(packet(&first_keyboard, VK_INSERT, insert, RI_KEY_E0, false, true), "Raw shortcut leaked before opening");
    require(packet(&first_keyboard, VK_INSERT, insert, RI_KEY_E0 | RI_KEY_BREAK, false),
        "Raw shortcut release changed owner");
    require(!packet(&first_keyboard, VK_F4, 0x3e, 0, true, false, true) &&
            !packet(&first_keyboard, VK_F4, 0x3e, RI_KEY_BREAK, true, false, true),
        "The Raw Input filter trapped a system shortcut");

    require(packet(&first_keyboard, 'W', w, 0, true), "Menu-owned key setup failed");
    input.clear(); // The game releases its devices when the window loses focus.
    require(!packet(&first_keyboard, 'W', w, RI_KEY_BREAK, false) &&
            !packet(&first_keyboard, 'W', w, 0, false) &&
            !packet(&first_keyboard, 'W', w, RI_KEY_BREAK, false), "Focus reset retained stale raw ownership");
}

} // namespace

int main() {
    try {
        WNDCLASSW win_class{};
        win_class.lpfnWndProc = game_proc;
        win_class.hInstance = GetModuleHandleW(nullptr);
        win_class.lpszClassName = L"NfsGuiInputTest";
        require(RegisterClassW(&win_class) != 0, "Could not register Win32 input test window class");
        keyboard_routes(false);
        keyboard_routes(true);
        mouse_close_routes();
        window_operations_and_disabled_input();
        destroyed_window_rebind();
        raw_keyboard_routes();
        std::cout << "Game and GUI kept their own keyboard sequences.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
