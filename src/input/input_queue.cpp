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
    const auto previous = generation_.load(std::memory_order_relaxed);
    if (InputQueue::enabled(previous) != enabled) reset_locked(previous, false, enabled);
}

bool InputQueue::close_if_current(Generation expected) {
    const std::scoped_lock lock(mutex_);
    if (!open(expected) || !current(expected)) return false;
    reset_locked(expected, false, true);
    return true;
}

bool InputQueue::push(std::span<const Event> packet) {
    const std::scoped_lock lock(mutex_);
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

void InputQueue::take(InputBatch& batch) {
    const std::scoped_lock lock(mutex_);
    batch.count = std::exchange(count_, 0);
    batch.generation = generation_.load(std::memory_order_relaxed);
    std::copy_n(events_.begin(), batch.count, batch.events.begin());
}

} // namespace nfs::input
