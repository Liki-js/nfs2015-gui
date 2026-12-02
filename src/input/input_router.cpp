#include "input_router.hpp"

#include <algorithm>
#include <utility>

namespace nfs::input {

KeyRoute InputRouter::legacy_key(LegacyKey key, bool open, bool enabled) {
    if (key.slot >= legacy_.size()) return {};
    auto& owner = legacy_[key.slot];
    if (!enabled) {
        owner = key.down ? Owner::game : Owner::none;
        return {};
    }

    if (key.down && owner == Owner::none) {
        // A repeat may be the first message seen after attaching or regaining focus.
        if (key.repeat) owner = Owner::game;
        else if (key.toggle && !key.system) {
            owner = Owner::shortcut;
            return {true, KeyAction::toggle};
        } else if (open && !key.system) {
            if (key.center) {
                owner = Owner::shortcut;
                return {true, KeyAction::center};
            }
            owner = Owner::menu;
        } else owner = Owner::game;
    }

    const Owner recipient = key.down ? owner : std::exchange(owner, Owner::none);
    if (recipient == Owner::game) return {key.down && open && !key.system};
    if (recipient == Owner::menu && open) return {true, KeyAction::menu};
    return {recipient != Owner::none};
}

bool InputRouter::cancelled_key(std::size_t slot) const {
    return slot < legacy_.size() && legacy_[slot] == Owner::cancelled;
}

bool InputRouter::raw_key(RawKey key, bool open, bool shortcut, bool system, bool held_at_open) {
    if (!key.code || !key.virtual_key || key.virtual_key >= 0xff) return false;
    const auto existing = std::ranges::find_if(raw_, [key](const RawPress& press) {
        return press.code == key.code && press.device == key.device;
    });
    if (!key.down) {
        if (existing == raw_.end()) return false;
        const bool captured = existing->captured;
        *existing = {};
        return captured;
    }
    if (existing != raw_.end()) return existing->captured || (open && !system);

    // Unknown makes may repeat a make that was forwarded when the table was
    // full. A newly free slot cannot establish a different owner for them.
    if (raw_saturated_) return false;
    const auto free = std::ranges::find(raw_, 0u, &RawPress::code);
    if (free == raw_.end()) {
        raw_saturated_ = true;
        return false;
    }
    const bool captured = !held_at_open && (shortcut || (open && !system));
    *free = {key.device, key.code, key.virtual_key, captured};
    return captured || (open && !system);
}

void InputRouter::exclude_tracked_keys(std::array<std::uint8_t, 256>& held) const {
    for (const auto& press : raw_) {
        if (press.code) held[press.virtual_key] = 0;
    }
}

InputRouter::MouseButtons* InputRouter::mouse_buttons(PointerPacket packet) {
    if (!packet.raw) return &legacy_mouse_;
    RawMouse* free = nullptr;
    for (auto& mouse : raw_mice_) {
        const bool idle = std::ranges::all_of(mouse.buttons, [](Owner owner) { return owner == Owner::none; });
        if (!idle && mouse.device == packet.device) return &mouse.buttons;
        if (idle && !free) free = &mouse;
    }
    if (!packet.down || raw_mouse_saturated_) return nullptr;
    if (!free) {
        raw_mouse_saturated_ = true;
        return nullptr;
    }
    free->device = packet.device;
    return &free->buttons;
}

PointerRoute InputRouter::pointer(PointerPacket packet, bool open) {
    if (!(packet.down | packet.up)) return {open};
    auto* buttons = mouse_buttons(packet);
    if (!buttons) return {};

    // Win32 delivers a raw mouse packet as a unit. Forward it if the game
    // needs any of its edges, while still completing existing GUI releases.
    bool forward = false;
    for (unsigned index = 0; index < mouse_button_count; ++index) {
        const unsigned bit = 1u << index;
        const Owner owner = (*buttons)[index];
        if ((owner == Owner::game || owner == Owner::shared) &&
            ((packet.up & bit) || (!open && (packet.down & bit)))) forward = true;
        if (owner == Owner::none && ((packet.up & bit) ||
                                     (!open && (packet.down & bit)))) forward = true;
    }
    PointerRoute result{!forward};
    for (unsigned index = 0; index < mouse_button_count; ++index) {
        const unsigned bit = 1u << index;
        auto& owner = (*buttons)[index];
        if (packet.down & bit) {
            if (forward) {
                // An inseparable packet may expose a duplicate down to the
                // game as well. Keep the GUI press active until a real up.
                owner = owner == Owner::menu || owner == Owner::shared ? Owner::shared : Owner::game;
            } else if (owner == Owner::none) {
                owner = Owner::menu;
                if (menu_buttons_[index]++ == 0) result.menu_down |= bit;
            }
        }
        if (packet.up & bit) {
            if ((owner == Owner::menu || owner == Owner::shared) && --menu_buttons_[index] == 0) result.menu_up |= bit;
            // Contradictory edges in a forwarded packet have no ordering
            // information. Preserve a possible game make until a clear up.
            owner = forward && (packet.down & bit) ? Owner::game : Owner::none;
        }
    }
    return result;
}

bool InputRouter::menu_button_held() const {
    return std::ranges::any_of(menu_buttons_, [](unsigned count) { return count != 0; });
}

void InputRouter::cancel_menu() {
    const auto cancel = [](auto& owners) {
        for (auto& owner : owners) {
            if (owner == Owner::menu) owner = Owner::cancelled;
            else if (owner == Owner::shared) owner = Owner::game;
        }
    };
    cancel(legacy_);
    cancel(legacy_mouse_);
    for (auto& mouse : raw_mice_) cancel(mouse.buttons);
    menu_buttons_.fill(0);
}

void InputRouter::pass_through() {
    const auto forget = [](auto& owners) {
        for (auto& owner : owners) {
            if (owner != Owner::game) owner = Owner::none;
        }
    };
    forget(legacy_);
    forget(legacy_mouse_);
    for (auto& mouse : raw_mice_) forget(mouse.buttons);
    for (auto& press : raw_) {
        if (press.captured) press = {};
    }
    menu_buttons_.fill(0);
}

void InputRouter::lose_focus() {
    *this = {};
}

} // namespace nfs::input
