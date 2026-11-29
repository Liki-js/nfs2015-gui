#include "game/window_input.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {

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
    return DefWindowProcW(window, message, wparam, lparam);
}

struct GameWindow {
    explicit GameWindow(GameKeys& keys)
        : hwnd(CreateWindowExW(0, L"NfsGuiInputTest", L"", 0, 0, 0, 32, 32,
                               HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), &keys)) {
        require(hwnd, "Could not create Win32 input test window");
    }
    ~GameWindow() { DestroyWindow(hwnd); }
    HWND hwnd;
};

void keyboard_routes(bool queued) {
    nfs::game::WindowInput input(VK_INSERT);
    GameKeys keys;
    const GameWindow game(keys);
    input.enable(true);
    require(input.attach(game.hwnd) && input.ready(game.hwnd), "Could not attach real game input handler");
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
    input.enable(true);
    require(input.attach(game.hwnd) && input.ready(game.hwnd), "Could not attach the mouse-close test window");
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
        raw_keyboard_routes();
        std::cout << "Game and GUI kept their own keyboard sequences.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
