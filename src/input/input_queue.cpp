#include "input_queue.hpp"

#include <algorithm>
#include <utility>

namespace nfs::input {

void InputQueue::reset_locked(Generation previous, bool open, bool enabled) {
    count_ = 0;
    constexpr auto mask = open_bit | enabled_bit;
    const auto flags = (open ? open_bit : 0u) | (enabled ? enabled_bit : 0u);
    generation_.store(((previous & ~mask) + mask + 1u) | flags, std::memory_order_release);
}

void InputQueue::set_open(bool open) {
    const std::scoped_lock lock(mutex_);
    const auto previous = generation_.load(std::memory_order_relaxed);
    const bool authorized = enabled(previous);
    reset_locked(previous, open && authorized, authorized);
}

void InputQueue::set_enabled(bool enabled) noexcept {
    const std::scoped_lock lock(mutex_);
    authorized_ = enabled;
    const auto previous = generation_.load(std::memory_order_relaxed);
    const bool interactive = enabled && target_available_;
    if (InputQueue::enabled(previous) != interactive) reset_locked(previous, false, interactive);
}

bool InputQueue::set_target_available(bool available) noexcept {
    const std::scoped_lock lock(mutex_);
    if (target_available_ == available) return false;
    target_available_ = available;
    const auto previous = generation_.load(std::memory_order_relaxed);
    reset_locked(previous, false, authorized_ && available);
    geometry_.fetch_add(1, std::memory_order_release);
    return true;
}

bool InputQueue::close_if_current(Generation expected) {
    const std::scoped_lock lock(mutex_);
    if (!open(expected) || !current(expected)) return false;
    reset_locked(expected, false, true);
    return true;
}

void InputQueue::change_geometry_locked(bool keep_open) {
    const auto previous = generation_.load(std::memory_order_relaxed);
    reset_locked(previous, keep_open && open(previous), enabled(previous));
    geometry_.fetch_add(1, std::memory_order_release);
}

void InputQueue::geometry_changed() {
    const std::scoped_lock lock(mutex_);
    change_geometry_locked(true);
}

bool InputQueue::close_for_geometry(GeometryRevision expected, Generation menu) {
    const std::scoped_lock lock(mutex_);
    if (geometry() != expected || !open(menu) || !current(menu)) return false;
    change_geometry_locked(false);
    return true;
}

bool InputQueue::push(std::span<const Event> packet, GeometryRevision observed) {
    const std::scoped_lock lock(mutex_);
    if (geometry() != observed) return false;
    for (const auto& event : packet) {
        if (event.kind == EventKind::move && count_ && events_[count_ - 1].kind == EventKind::move) {
            events_[count_ - 1] = event;
            continue;
        }
        if (count_ == events_.size()) {
            const auto previous = generation_.load(std::memory_order_relaxed);
            reset_locked(previous, open(previous), enabled(previous));
            return false;
        }
        events_[count_++] = event;
    }
    return true;
}

bool InputQueue::take(InputBatch& batch, GeometryRevision observed, bool new_geometry) {
    const std::scoped_lock lock(mutex_);
    if (geometry() != observed) {
        batch.generation = 0;
        batch.count = 0;
        return false;
    }
    if (new_geometry) change_geometry_locked(true);
    batch.count = std::exchange(count_, 0);
    batch.generation = generation_.load(std::memory_order_relaxed);
    batch.geometry = geometry();
    std::copy_n(events_.begin(), batch.count, batch.events.begin());
    return true;
}

} // namespace nfs::input
