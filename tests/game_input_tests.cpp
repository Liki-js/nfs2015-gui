#include "window_input.hpp"
#include "imgui_input_adapter.hpp"
#include "gui.hpp"
#include "log.hpp"

#include <imgui_internal.h>

#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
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
    nfs::input::InputRouter input;
    int first_keyboard{}, second_keyboard{};
    const auto packet = [&](HANDLE device, USHORT key, USHORT scan, USHORT flags, bool open,
                            bool shortcut = false, bool system = false, bool held_at_open = false) {
        RAWKEYBOARD raw{};
        raw.MakeCode = scan;
        raw.Flags = flags;
        raw.VKey = key;
        return input.raw_key(raw_key_event(device, raw), open, shortcut, system, held_at_open);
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
    input.lose_focus(); // The game releases its devices when the window loses focus.
    require(!packet(&first_keyboard, 'W', w, RI_KEY_BREAK, false) &&
            !packet(&first_keyboard, 'W', w, 0, false) &&
            !packet(&first_keyboard, 'W', w, RI_KEY_BREAK, false), "Focus reset retained stale raw ownership");
}

void overflow_and_late_frame() {
    WindowInput input(VK_INSERT);
    GameKeys keys;
    const GameWindow game(keys, nullptr);
    attach_input(input, game.hwnd);
    const auto key = [&](UINT message, WPARAM value, LPARAM flags = 0) {
        SendMessageW(game.hwnd, message, value, flags | 1);
    };
    const auto overflow = [&] {
        const auto generation = input.menu_session();
        for (std::size_t i = 0; i <= nfs::input::InputBatch::capacity; ++i) {
            SendMessageW(game.hwnd, WM_CHAR, 'x', 1);
        }
        require(input.open() && input.menu_session() != generation, "Queue did not reset inside the open menu");
    };
    const auto toggle = [&] {
        key(WM_KEYDOWN, VK_INSERT);
        key(WM_KEYUP, VK_INSERT, released);
    };
    const auto mouse = [&](UINT message, int x, int y) {
        SendMessageW(game.hwnd, message, message == WM_LBUTTONDOWN ? MK_LBUTTON : 0, MAKELPARAM(x, y));
    };

    SendMessageW(game.hwnd, WM_SETFOCUS, 0, 0);
    key(WM_KEYDOWN, 'W');
    toggle();
    const LPARAM a_scan = static_cast<LPARAM>(MapVirtualKeyW('A', MAPVK_VK_TO_VSC)) << 16;
    require(a_scan != 0, "Could not map the test character on the current keyboard layout");
    key(WM_KEYDOWN, 'A', a_scan);
    require(keys.legacy['W'].down && !keys.legacy['A'].down, "Held game and GUI key precondition failed");

    const std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> context(
        ImGui::CreateContext(), ImGui::DestroyContext);
    auto& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.DisplaySize = {1280, 800};
    constexpr nfs::gui::OutputGeometry projection{{1280, 800}, {{0, 0}, {1280, 800}}};
    nfs::gui::Gui gui;
    nfs::Log log({});
    gui.init({}, log);
    gui.configure(io.DisplaySize, 1.0f);
    struct ScaleWidget { ImVec4 bounds{}; bool seen{}; } scale;
    gui.watch({&scale, [](void* context, const char* label, ImVec2 min, ImVec2 max) {
        if (std::string_view(label) == "Interface scale") {
            auto& widget = *static_cast<ScaleWidget*>(context);
            widget.bounds = {min.x, min.y, max.x, max.y};
            widget.seen = true;
        }
    }});
    ImGuiInputAdapter adapter;
    const auto read = [&] { return adapter.read(input, input.geometry_revision(), false); };
    const auto draw = [&](const InputFrame& frame) {
        adapter.apply(frame, io, gui, nullptr, projection);
        gui.begin_frame(1.0f / 60.0f, true);
        gui.draw(ImTextureID_Invalid, false, frame.validity());
        ImGui::EndFrame();
    };
    for (int i = 0; i < 3; ++i) draw(read());
    const auto [left, top, right, bottom] = scale.bounds;
    require(right > left && bottom > top, "Scale slider was not available");
    const int x = static_cast<int>(left + (right - left) * .1f);
    const int y = static_cast<int>((top + bottom) * .5f);
    const auto before = gui.settings();
    mouse(WM_MOUSEMOVE, x, y);
    draw(read());
    mouse(WM_LBUTTONDOWN, x, y);
    draw(read());
    require(GetCapture() == game.hwnd && ImGui::GetActiveID() && io.MouseDown[0] && gui.settings() == before,
            "The scale test did not start an uncommitted native drag");

    mouse(WM_LBUTTONUP, x, y);
    const auto released_frame = read();
    adapter.apply(released_frame, io, gui, nullptr, projection);
    gui.begin_frame(1.0f / 60.0f, true);
    require(ImGui::IsMouseReleased(ImGuiMouseButton_Left), "Stale frame did not see the original native release");
    input.request_close(game.hwnd, released_frame.generation);
    struct ResetDuringDraw {
        nfs::gui::InputValidity original;
        const decltype(overflow)& reset;
        const ScaleWidget& widget;
        mutable bool observed_current{};
        bool sample() const noexcept {
            const bool current = original.valid();
            if (current && widget.seen && !observed_current) {
                observed_current = true;
                reset();
            }
            return current;
        }
    } reset{released_frame.validity(), overflow, scale};
    scale.seen = false;
    const nfs::gui::InputValidity interleaved{
        &reset,
        [](const void* data) noexcept { return static_cast<const ResetDuringDraw*>(data)->sample(); },
        [](const void* data, void* mutation_data, nfs::gui::InputValidity::Mutation mutation) noexcept {
            const auto& state = *static_cast<const ResetDuringDraw*>(data);
            // Hold the observation while the window publishes the reset,
            // after the release was processed and before the state write.
            static_cast<void>(state.sample());
            return state.original.commit([&]() noexcept { mutation(mutation_data); });
        }
    };
    gui.draw(ImTextureID_Invalid, false, interleaved);
    ImGui::EndFrame();
    require(reset.observed_current && !released_frame.validity().valid() && gui.settings() == before,
            "A release already in the render frame committed after the concurrent reset");

    input.wants_text(released_frame.generation, true);
    MSG posted{};
    while (PeekMessageW(&posted, game.hwnd, 0, 0, PM_REMOVE)) DispatchMessageW(&posted);
    require(input.open(), "A delayed close survived an in-session reset");
    key(WM_KEYUP, 'W', released);
    key(WM_KEYDOWN, 'A', previous_down | a_scan);
    SendMessageW(game.hwnd, WM_CHAR, 'a', a_scan | 1);
    key(WM_KEYUP, 'A', released | a_scan);
    require(!keys.legacy['W'].down && keys.legacy['W'].releases == 1 && keys.legacy['A'].releases == 0,
            "Queue reset lost a game pair or revived a GUI key");
    gui.center();
    auto moved = gui.settings();
    moved.position_x = 0.2f;
    require(gui.apply_settings(moved), "Could not move the GUI before Home");
    key(WM_KEYDOWN, VK_HOME);
    key(WM_KEYUP, VK_HOME, released);
    ImGui::GetCurrentContext()->WantTextInputNextFrame = 1;
    const auto recovered = read();
    adapter.apply(recovered, io, gui, nullptr, projection);
    gui.begin_frame(1.0f / 60.0f, true);
    require(gui.settings().position_x == 0.5f && io.InputQueueCharacters.empty() &&
            !io.WantTextInput && !io.MouseDown[0], "Old text, feedback or mouse state was restored");
    gui.draw(ImTextureID_Invalid, false, recovered.validity());
    ImGui::EndFrame();

    mouse(WM_MOUSEMOVE, x, y);
    draw(read());
    mouse(WM_LBUTTONDOWN, x, y);
    draw(read());
    require(ImGui::GetActiveID() && GetCapture() == game.hwnd, "A new gesture did not start after overflow");
    mouse(WM_MOUSEMOVE, x + 120, y);
    const auto stale_press = read();
    overflow();
    require(GetCapture() != game.hwnd, "Overflow left Win32 mouse capture active");
    draw(stale_press);
    mouse(WM_LBUTTONDOWN, x, y);
    draw(read());
    require(!ImGui::GetActiveID() && !io.MouseDown[0], "A still-held button reactivated the slider after reset");
    mouse(WM_LBUTTONUP, x, y);
    draw(read());
    require(gui.settings().scale == before.scale, "A late release committed the cancelled slider");
    mouse(WM_LBUTTONDOWN, x, y);
    draw(read());
    mouse(WM_LBUTTONUP, x, y);
    draw(read());
    require(gui.settings().scale < before.scale && gui.settings().scale >= nfs::setting_limits::scale.min,
            "A fresh scale gesture did not commit on release");

    for (const bool buffer_first : {false, true}) {
        const auto geometry_settings = gui.settings();
        mouse(WM_MOUSEMOVE, x, y);
        draw(read());
        mouse(WM_LBUTTONDOWN, x, y);
        draw(read());
        require(ImGui::GetActiveID() && GetCapture() == game.hwnd, "Resize fixture could not hold the scale slider");
        const auto observed = input.geometry_revision();
        mouse(WM_LBUTTONUP, x + 120, y);
        const auto old_geometry = read();
        adapter.apply(old_geometry, io, gui, nullptr, projection);
        gui.begin_frame(1.0f / 60.0f, true);
        require(old_geometry.validity().valid() && ImGui::IsMouseReleased(ImGuiMouseButton_Left),
                "The old frame did not observe a valid release before resize");
        const auto notification = [&] {
            SendMessageW(game.hwnd, WM_DPICHANGED, MAKEWPARAM(144, 144), 0);
        };
        if (!buffer_first) notification();
        const auto next_geometry = adapter.read(input, observed, true);
        require((next_geometry.generation != 0) == buffer_first, "Geometry and input batch were taken independently");
        if (buffer_first) notification();
        gui.draw(ImTextureID_Invalid, false, old_geometry.validity());
        ImGui::EndFrame();
        require(gui.settings() == geometry_settings && input.open() && !old_geometry.validity().valid(),
                "A release from the old presentation changed the configuration");
        draw(read());
    }

    const auto panel = gui.panel_rect();
    const auto before_drag = gui.settings();
    const int drag_x = static_cast<int>(panel.x + (panel.z - panel.x) * 0.43f);
    const int drag_y = static_cast<int>(panel.y + 5.0f);
    mouse(WM_MOUSEMOVE, drag_x, drag_y);
    draw(read());
    mouse(WM_LBUTTONDOWN, drag_x, drag_y);
    draw(read());
    mouse(WM_MOUSEMOVE, drag_x + 110, drag_y + 35);
    const auto drag_frame = read();
    adapter.apply(drag_frame, io, gui, nullptr, projection);
    gui.begin_frame(1.0f / 60.0f, true);
    require(drag_frame.validity().valid() && ImGui::GetCurrentContext()->MovingWindow && io.MouseDown[0],
            "The old frame did not hold an active panel drag");
    SendMessageW(game.hwnd, WM_DPICHANGED, MAKEWPARAM(192, 192), 0);
    const auto prepared = gui.prepare_panel(drag_frame.validity());
    gui.draw_prepared(prepared, {}, false, drag_frame.validity());
    ImGui::EndFrame();
    require(gui.settings() == before_drag && prepared.position.x == panel.x && prepared.position.y == panel.y &&
            !drag_frame.validity().valid(), "Stale geometry published a drag during panel preparation");
    mouse(WM_LBUTTONUP, drag_x + 110, drag_y + 35);
    draw(read());

    constexpr nfs::gui::OutputGeometry offset{{1280, 800}, {{32, 44}, {640, 400}}};
    const auto draw_offset = [&] {
        const auto frame = read();
        adapter.apply(frame, io, gui, nullptr, offset);
        gui.begin_frame(1.0f / 60.0f, true);
        gui.draw(ImTextureID_Invalid, false, frame.validity());
        ImGui::EndFrame();
    };
    SendMessageW(game.hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(704, 488));
    draw_offset();
    const int mapped_x = 32 + static_cast<int>((left + (right - left) * .75f) * .5f);
    const int mapped_y = 44 + y / 2;
    mouse(WM_MOUSEMOVE, mapped_x, mapped_y);
    draw_offset();
    mouse(WM_LBUTTONDOWN, mapped_x, mapped_y);
    draw_offset();
    require(ImGui::GetActiveID() && io.MouseDown[0], "The client offset moved the native hit target");
    const auto previous_scale = gui.settings().scale;
    mouse(WM_LBUTTONUP, 0, mapped_y);
    draw_offset();
    require(gui.settings().scale == nfs::setting_limits::scale.min && gui.settings().scale <= previous_scale &&
            !io.MouseDown[0] && GetCapture() != game.hwnd, "The release outside the presentation did not finish its gesture");
    mouse(WM_LBUTTONDOWN, 0, mapped_y);
    draw_offset();
    require(!io.MouseDown[0] && !ImGui::GetActiveID(), "A press outside the presentation activated ImGui");
    mouse(WM_LBUTTONUP, 0, mapped_y);
    draw_offset();

    const auto posted_settings = gui.settings();
    require(PostMessageW(game.hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(x + 120, y)) &&
            PostMessageW(game.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x + 120, y)) &&
            PostMessageW(game.hwnd, WM_LBUTTONUP, 0, MAKELPARAM(x + 120, y)),
            "Could not queue an old native gesture");
    SendMessageW(game.hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(1280, 800));
    while (PeekMessageW(&posted, game.hwnd, 0, 0, PM_REMOVE)) DispatchMessageW(&posted);
    for (int i = 0; i < 4; ++i) draw(read());
    require(gui.settings() == posted_settings && !ImGui::GetActiveID() && !io.MouseDown[0],
            "Undispatched pre-resize window messages reactivated the slider");

    struct Clipboard {
        const decltype(overflow)& reset;
        unsigned writes{};
        bool expected{};
    } clipboard{overflow};
    auto& platform = ImGui::GetPlatformIO();
    const auto set_clipboard = platform.Platform_SetClipboardTextFn;
    const auto clipboard_data = platform.Platform_ClipboardUserData;
    platform.Platform_ClipboardUserData = &clipboard;
    platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
        auto& state = *static_cast<Clipboard*>(ImGui::GetPlatformIO().Platform_ClipboardUserData);
        ++state.writes;
        state.expected = std::string_view(text) == "accepted";
        // A native setter may dispatch window work. This would deadlock under the queue lock.
        state.reset();
    };
    const auto clipboard_frame = read();
    {
        const ClipboardCommit gate{clipboard_frame.validity()};
        ImGui::SetClipboardText("accepted");
        ImGui::SetClipboardText("stale");
    }
    platform.Platform_SetClipboardTextFn = set_clipboard;
    platform.Platform_ClipboardUserData = clipboard_data;
    require(clipboard.writes == 1 && clipboard.expected && !clipboard_frame.validity().valid(),
            "The clipboard command was not admitted atomically or work survived the reset");

    toggle();
    key(WM_KEYDOWN, 'D');
    toggle();
    SendMessageW(game.hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
    require(!input.open(), "Minimizing without a focus message left the menu active");
    key(WM_KEYUP, 'D', released);
    require(!keys.legacy['D'].down && keys.legacy['D'].releases == 1,
            "Minimizing lost a game release without ending its focus");
    SendMessageW(game.hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(1280, 800));
    toggle();
    require(input.open(), "The menu did not reopen after restore");

    toggle();
    key(WM_KEYDOWN, 'S');
    toggle();
    key(WM_KEYDOWN, 'B');
    const auto retired = read();
    input.revoke();
    const WindowOperation detach{1, 2, WindowAction::detach};
    require(input.publish(game.hwnd, detach) && input.dispatch(detach), "Could not queue recovery detach");
    while (PeekMessageW(&posted, game.hwnd, 0, 0, PM_REMOVE)) DispatchMessageW(&posted);
    require(input.completed(detach), "Could not detach the old graphics binding");
    attach_input(input, game.hwnd, {2, 3, WindowAction::attach});
    SendMessageW(game.hwnd, WM_SETFOCUS, 0, 0);
    toggle();
    require(input.open() && !retired.validity().valid(), "Rebinding admitted a retired render batch");
    key(WM_KEYDOWN, 'S', previous_down);
    key(WM_KEYUP, 'S', released);
    require(!keys.legacy['S'].down && keys.legacy['S'].presses == 1 && keys.legacy['S'].releases == 1,
            "A release was lost during same-window device recovery");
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
        overflow_and_late_frame();
        std::cout << "Win32 and ImGui input ownership, reset and recovery passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
