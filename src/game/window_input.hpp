#pragma once

#include "game/raw_keyboard.hpp"

#include <array>
#include <atomic>
#include <mutex>

struct ImGuiIO;
namespace nfs::gui { class Gui; }

namespace nfs::game {

class WindowInput {
public:
    explicit WindowInput(int menu_key);
    bool attach(HWND window);
    void enable(bool value);
    [[nodiscard]] bool ready(HWND window) const {
        return window_.load(std::memory_order_acquire) == window && ready_.load(std::memory_order_acquire);
    }
    [[nodiscard]] UINT_PTR menu_session() const {
        const auto state = menu_state_.load(std::memory_order_acquire);
        return (state & 1u) && enabled_.load(std::memory_order_acquire) ? state : 0;
    }
    [[nodiscard]] bool open() const { return menu_session() != 0; }
    void request_close(HWND window, UINT_PTR session);
    void apply(ImGuiIO& io, gui::Gui& gui, HWND window, const RECT& client);
    void wants_text(bool value) { wants_text_.store(value, std::memory_order_relaxed); }

private:
    enum class Kind { reset, focus, move, button, wheel, key, text, center };
    enum class KeyOwner : unsigned char { none, game, menu, shortcut };
    struct Event {
        Kind kind;
        unsigned value{};
        unsigned modifiers{};
        bool pressed{};
        float x{};
        float y{};
    };

    static LRESULT CALLBACK attach_hook(int code, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK mouse_hook(int code, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam,
                                        LPARAM lparam, UINT_PTR id, DWORD_PTR ref);
    LRESULT process(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    bool process_key(HWND window, UINT message, WPARAM key, LPARAM state);
    bool process_mouse(HWND window, UINT message, WPARAM wparam, LPARAM position);
    bool process_raw_input(HWND window, WPARAM source, LPARAM handle);
    bool process_raw_mouse(HWND window, const RAWMOUSE& mouse);
    void button(HWND window, unsigned index, bool down);
    void refresh_raw_devices(HWND window);
    void start_mouse(HWND window);
    void toggle(HWND window);
    void close_menu(HWND window);
    void cancel(HWND window);
    void detach(HWND window);
    void position(LPARAM client_position);
    void push(Event event);
    void sample_mouse(ImGuiIO& io, HWND window, const RECT& client, float scale_x, float scale_y, bool sample_position);

    static std::atomic<WindowInput*> pending_;
    static std::atomic<WindowInput*> mouse_owner_;
    static constexpr UINT_PTR subclass_id = 1;
    static constexpr std::size_t queue_capacity = 256;
    static constexpr WPARAM install_message = 0, cancel_message = 1, detach_message = 2, close_message = 3;

    const UINT attach_message_;
    const WPARAM menu_key_;
    std::atomic<HWND> window_{};
    std::atomic<HHOOK> hook_{};
    std::atomic_bool ready_{};
    std::atomic_bool enabled_{};
    // Odd when open. Only the window thread advances this counter.
    std::atomic<UINT_PTR> menu_state_{};
    std::atomic_bool wants_text_{};
    std::mutex events_mutex_;
    std::array<Event, queue_capacity> events_;
    std::size_t event_count_{};
    std::atomic_bool native_buttons_{};

    // Owned by the game window's thread.
    std::array<KeyOwner, 512> key_owners_{};
    RawKeyboard raw_keys_;
    std::array<BYTE, 256> held_at_open_{};
    unsigned held_buttons_{};
    bool owns_capture_{};
    bool focused_{};
    HHOOK mouse_hook_{};
    HWND raw_mouse_{};
    bool raw_keyboard_{};

    // Used on the render thread for an input path with no Win32 button messages.
    unsigned sampled_buttons_{};
    unsigned previously_held_{};
    bool sampling_mouse_{};
};

} // namespace nfs::game
