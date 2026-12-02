#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace nfs::input {

struct LegacyKey {
    std::size_t slot;
    bool down;
    bool repeat;
    bool system;
    bool toggle;
    bool center;
};

struct RawKey {
    std::uintptr_t device;
    unsigned code;
    unsigned virtual_key;
    bool down;
};

enum class KeyAction { none, menu, toggle, center };

struct KeyRoute {
    bool consume{};
    KeyAction action{};
};

inline constexpr unsigned mouse_button_count = 5;

struct PointerPacket {
    unsigned down{};
    unsigned up{};
    std::uintptr_t device{};
    bool raw{};
};

struct PointerRoute {
    bool consume{};
    unsigned menu_down{};
    unsigned menu_up{};
};

// Each message channel tracks the recipient of its own initial press. All
// calls belong to the producer, including cancellation and passive tracking.
class InputRouter {
public:
    KeyRoute legacy_key(LegacyKey key, bool open, bool enabled);
    [[nodiscard]] bool cancelled_key(std::size_t slot) const;
    bool raw_key(RawKey key, bool open, bool shortcut, bool system, bool held_at_open);
    void exclude_tracked_keys(std::array<std::uint8_t, 256>& held) const;
    PointerRoute pointer(PointerPacket packet, bool open);
    [[nodiscard]] bool menu_button_held() const;

    void cancel_menu();
    void pass_through();
    void lose_focus();

private:
    enum class Owner : std::uint8_t { none, game, menu, shortcut, cancelled, shared };
    using MouseButtons = std::array<Owner, mouse_button_count>;

    struct RawPress {
        std::uintptr_t device{};
        unsigned code{};
        unsigned virtual_key{};
        bool captured{};
    };
    struct RawMouse {
        std::uintptr_t device{};
        MouseButtons buttons{};
    };

    MouseButtons* mouse_buttons(PointerPacket packet);

    std::array<Owner, 512> legacy_{};
    std::array<RawPress, 256> raw_{};
    bool raw_saturated_{};
    MouseButtons legacy_mouse_{};
    std::array<RawMouse, 16> raw_mice_{};
    bool raw_mouse_saturated_{};
    std::array<unsigned, mouse_button_count> menu_buttons_{};
};

} // namespace nfs::input
