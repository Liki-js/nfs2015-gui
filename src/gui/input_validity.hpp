#pragma once

namespace nfs::gui {

// valid() is a snapshot for transient drawing. Use commit() to publish
// persistent GUI state or accept a deferred external command.
class InputValidity {
public:
    using Mutation = void (*)(void*) noexcept;
    using Current = bool (*)(const void*) noexcept;
    using Commit = bool (*)(const void*, void*, Mutation) noexcept;

    InputValidity() = default;
    InputValidity(const void* context, Current current, Commit commit_current) noexcept
        : context_(context), current_(current), commit_current_(commit_current) {}

    [[nodiscard]] bool valid() const noexcept { return !current_ || current_(context_); }

    template<class Apply>
    [[nodiscard]] bool commit(Apply apply) const noexcept {
        static_assert(noexcept(apply()));
        if (commit_current_) {
            return commit_current_(context_, &apply, [](void* data) noexcept { (*static_cast<Apply*>(data))(); });
        }
        if (current_) return false;
        apply();
        return true;
    }

private:
    const void* context_{};
    Current current_{};
    Commit commit_current_{};
};

} // namespace nfs::gui
