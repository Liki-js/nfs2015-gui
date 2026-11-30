#pragma once

#include <Windows.h>

#include <algorithm>
#include <array>

namespace nfs::game {

class RawKeyboard {
public:
    bool consume(HANDLE device, const RAWKEYBOARD& key, bool menu_open, bool shortcut, bool system,
                 bool held_at_open) {
        if (key.VKey == 0 || key.VKey >= 0xff) return false;
        const unsigned code = (key.MakeCode ? key.MakeCode : (0x10000u | key.VKey)) |
            ((key.Flags & (RI_KEY_E0 | RI_KEY_E1)) << 17);
        const auto existing = std::find_if(pressed_.begin(), pressed_.end(), [=](const Press& press) {
            return press.code == code && press.device == device;
        });

        if (key.Flags & RI_KEY_BREAK) {
            if (existing == pressed_.end()) return false;
            const bool captured = existing->captured;
            *existing = {};
            return captured;
        }
        if (existing != pressed_.end()) return existing->captured || (menu_open && !system);

        const auto free = std::find_if(pressed_.begin(), pressed_.end(), [](const Press& press) {
            return press.code == 0;
        });
        if (free == pressed_.end()) return false;
        // Raw makes have no previous-state flag. Preserve releases for keys
        // that were already held when capture began, even if we missed a make.
        const bool captured = shortcut || (menu_open && !system && !held_at_open);
        *free = {device, code, key.VKey, captured};
        return captured || (menu_open && !system);
    }

    void exclude_tracked_keys(std::array<BYTE, 256>& held) const {
        for (const auto& press : pressed_) {
            if (press.code) held[press.virtual_key] = 0;
        }
    }

    void clear() { pressed_.fill({}); }
    void forget_captured() {
        for (auto& press : pressed_) {
            if (press.captured) press = {};
        }
    }

private:
    struct Press {
        HANDLE device{};
        unsigned code{};
        USHORT virtual_key{};
        bool captured{};
    };
    std::array<Press, 256> pressed_{};
};

} // namespace nfs::game
