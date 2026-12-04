#pragma once

#include "input_queue.hpp"
#include "input_router.hpp"
#include "runtime_lifecycle.hpp"

#include <Windows.h>

#include <array>
#include <atomic>
#include <mutex>

namespace nfs::game {

[[nodiscard]] input::RawKey raw_key_event(HANDLE device, const RAWKEYBOARD& key) noexcept;

class WindowInput {
public:
    explicit WindowInput(int menu_key, void* context = nullptr, void (*notify)(void*) noexcept = nullptr);
    bool publish(HWND window, WindowOperation operation);
    bool dispatch(WindowOperation operation);
    [[nodiscard]] bool completed(WindowOperation operation) const;
    [[nodiscard]] bool destroyed(BindingId binding) const;
    void discard_bootstrap(HWND window, BindingId binding);
    bool authorize(HWND window, WindowOperation operation);
    void revoke() noexcept { events_.set_enabled(false); }
    void set_target_available(bool available);
    [[nodiscard]] input::Generation menu_session() const {
        const auto generation = events_.generation();
        return input::InputQueue::open(generation) ? generation : 0;
    }
    [[nodiscard]] bool open() const { return menu_session() != 0; }
    void request_close(HWND window, input::Generation generation);
    [[nodiscard]] input::GeometryRevision geometry_revision() const noexcept { return events_.geometry(); }
    void take_input(input::InputBatch& batch, input::GeometryRevision observed, bool replace_geometry);
    bool close_for_geometry(input::GeometryRevision observed, input::Generation menu);
    [[nodiscard]] bool current(input::Generation generation) const noexcept {
        return events_.current(generation);
    }
    template<class Apply>
    [[nodiscard]] bool commit(input::Generation generation, Apply&& apply) noexcept {
        return events_.commit(generation, apply);
    }
    [[nodiscard]] bool native_buttons() const { return native_buttons_.load(std::memory_order_relaxed); }
    void wants_text(input::Generation generation, bool value);

private:
    enum class Delivery { pending, handling, complete };
    struct Request {
        HWND window;
        WindowOperation operation;
        Delivery delivery{Delivery::pending};
    };
    static LRESULT CALLBACK attach_hook(int code, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK mouse_hook(int code, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam,
                                        LPARAM lparam, UINT_PTR id, DWORD_PTR ref);
    LRESULT process(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    bool process_key(HWND window, UINT message, WPARAM key, LPARAM state, input::GeometryRevision observed);
    bool process_mouse(HWND window, UINT message, WPARAM wparam, LPARAM position,
                       input::GeometryRevision observed, bool stale = false);
    bool process_raw_input(HWND window, WPARAM source, LPARAM handle, bool interactive, input::GeometryRevision observed);
    bool process_raw_mouse(HWND window, HANDLE device, const RAWMOUSE& mouse, bool open, input::GeometryRevision observed);
    void pointer_events(HWND window, input::GeometryRevision observed, input::PointerRoute route, std::optional<input::Event> position,
                        std::optional<input::Event> wheel = std::nullopt);
    void release_capture(HWND window);
    void refresh_raw_devices(HWND window);
    void remember_unobserved_keys(HWND window);
    void start_mouse(HWND window);
    void toggle(HWND window, input::GeometryRevision observed);
    void close_menu(HWND window);
    void finish_close(HWND window);
    void cancel_interaction(HWND window);
    [[nodiscard]] bool enabled() const noexcept { return input::InputQueue::enabled(events_.generation()); }
    [[nodiscard]] unsigned gui_modifiers() const;
    void handle_operation(HWND window, WPARAM action, LPARAM id);
    void detach(HWND window, std::optional<WindowOperation> operation = std::nullopt);
    void pass_through(HWND window);
    [[nodiscard]] input::GeometryRevision observe_geometry(HWND window);
    [[nodiscard]] bool stale_pointer(DWORD message_time) const noexcept;
    void notify_geometry();
    void push(HWND window, input::GeometryRevision observed, std::span<const input::Event> packet);
    void push(HWND window, input::GeometryRevision observed, input::Event event) {
        push(window, observed, std::span{&event, 1});
    }

    static std::atomic<WindowInput*> pending_;
    static std::atomic<WindowInput*> mouse_owner_;
    static constexpr UINT_PTR subclass_id = 1;
    static constexpr WPARAM close_message = 3;
    static constexpr WPARAM geometry_message = 4;

    const UINT attach_message_;
    const WPARAM menu_key_;
    void* const context_;
    void (*const notify_)(void*) noexcept;
    mutable std::mutex operation_mutex_;
    std::optional<Request> request_;
    BindingId window_binding_{};
    std::atomic<BindingId> destroyed_binding_{};
    HHOOK attach_hook_handle_{};
    std::atomic<HWND> window_{};
    std::atomic_bool ready_{};
    input::InputQueue events_;
    std::atomic<input::Generation> text_generation_{};
    std::atomic_bool native_buttons_{};

    // Owned by the game window's thread.
    input::InputRouter router_;
    input::GeometryRevision window_geometry_{};
    ULONGLONG window_geometry_time_{};
    std::array<BYTE, 256> held_at_open_{};
    std::array<BYTE, 256> unobserved_keys_{};
    bool owns_capture_{};
    bool focused_{};
    bool minimized_{};
    bool routing_{};
    HHOOK mouse_hook_{};
    bool raw_mouse_{};
    bool raw_keyboard_{};
};

} // namespace nfs::game
