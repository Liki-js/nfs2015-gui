#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>

namespace nfs::input {

enum class EventKind { focus, move, button, wheel, key, text, center };

enum Modifier : unsigned { ctrl = 1, shift = 2, alt = 4, super = 8 };

struct Event {
    EventKind kind{};
    unsigned value{};
    unsigned modifiers{};
    bool pressed{};
    float x{};
    float y{};
    std::uint32_t key_flags{};
};

using Generation = std::uint64_t;
using GeometryRevision = std::uint64_t;

struct InputBatch {
    static constexpr std::size_t capacity = 256;
    std::array<Event, capacity> events;
    std::size_t count{};
    Generation generation{};
    GeometryRevision geometry{};
};

// The generation carries open and authorization flags so a reader can
// observe them together. Every invalidation and data commit uses mutex_.
class InputQueue {
public:
    void set_open(bool open);
    void set_enabled(bool enabled) noexcept;
    [[nodiscard]] bool set_target_available(bool available) noexcept;
    [[nodiscard]] bool close_if_current(Generation expected);
    void geometry_changed();
    [[nodiscard]] bool close_for_geometry(GeometryRevision expected, Generation menu);
    [[nodiscard]] bool push(std::span<const Event> packet, GeometryRevision geometry);
    [[nodiscard]] bool take(InputBatch& batch, GeometryRevision observed, bool new_geometry = false);
    [[nodiscard]] GeometryRevision geometry() const noexcept { return geometry_.load(std::memory_order_acquire); }
    [[nodiscard]] Generation generation() const noexcept { return generation_.load(std::memory_order_acquire); }
    [[nodiscard]] static bool open(Generation generation) noexcept { return (generation & open_bit) != 0; }
    [[nodiscard]] static bool enabled(Generation generation) noexcept { return (generation & enabled_bit) != 0; }
    [[nodiscard]] bool current(Generation expected) const noexcept {
        return enabled(expected) && generation() == expected;
    }

    // The callback can only publish prepared data. It cannot call a backend,
    // wait for another thread, or acquire another lock.
    template<class Commit>
    [[nodiscard]] bool commit(Generation expected, Commit&& apply) noexcept {
        const std::scoped_lock lock(mutex_);
        if (!open(expected) || !current(expected)) return false;
        static_assert(noexcept(apply()));
        apply();
        return true;
    }

private:
    static constexpr Generation open_bit = 1u;
    static constexpr Generation enabled_bit = 2u;
    void reset_locked(Generation previous, bool open, bool enabled);
    void change_geometry_locked(bool keep_open);

    std::mutex mutex_;
    std::array<Event, InputBatch::capacity> events_;
    std::size_t count_{};
    bool authorized_{};
    bool target_available_{true};
    std::atomic<Generation> generation_{};
    std::atomic<GeometryRevision> geometry_{};
};

} // namespace nfs::input
