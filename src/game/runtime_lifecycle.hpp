#pragma once

#include <cstdint>
#include <optional>

namespace nfs::game {

enum class RuntimeState { waiting_for_target, binding, ready, suspended, recovering, disabled };
enum class WindowAction : unsigned { attach, cancel, detach };
using BindingId = std::uint64_t;
using RuntimeTime = std::uint64_t; // Monotonic milliseconds.

struct WindowOperation {
    BindingId binding;
    std::uint64_t id;
    WindowAction action;

    bool operator==(const WindowOperation&) const = default;
};

class RuntimeLifecycle {
public:
    static constexpr RuntimeTime recovery_budget = 4000;

    [[nodiscard]] RuntimeState state() const { return state_; }
    [[nodiscard]] BindingId binding() const { return binding_; }
    [[nodiscard]] RuntimeTime deadline() const { return deadline_; }
    [[nodiscard]] bool accepts(BindingId binding) const { return binding && binding_ == binding; }
    [[nodiscard]] bool awaiting_window() const { return operation_ && !confirmed_; }
    [[nodiscard]] bool window_confirmed() const { return confirmed_; }
    [[nodiscard]] const std::optional<WindowOperation>& operation() const { return operation_; }

    [[nodiscard]] static constexpr bool allows(RuntimeState from, RuntimeState to) {
        using enum RuntimeState;
        if (from == disabled || from == to) return false;
        if (to == disabled) return true;
        switch (from) {
        case waiting_for_target: return to == binding;
        case binding: return to == ready || to == recovering || to == waiting_for_target;
        case ready: return to == suspended || to == recovering || to == waiting_for_target;
        case suspended: return to == ready || to == recovering || to == waiting_for_target;
        case recovering: return to == binding || to == waiting_for_target;
        case disabled: return false;
        }
        return false;
    }

    bool transition(RuntimeState next, RuntimeTime now) noexcept {
        using enum RuntimeState;
        if (!allows(state_, next)) return false;
        if (deadline_ && now >= deadline_ && next != disabled && next != waiting_for_target) return false;
        if (next == ready && !confirmed_) return false;
        if (next == binding && state_ == recovering && !confirmed_) return false;

        state_ = next;
        operation_.reset();
        confirmed_ = false;
        if (next == binding) {
            binding_ = ++last_binding_;
            retiring_ = 0;
        } else if (next == recovering) {
            retiring_ = binding_;
            binding_ = 0;
        } else if (next == waiting_for_target || next == disabled) {
            binding_ = retiring_ = 0;
        }
        if (next == ready || next == waiting_for_target || next == disabled) deadline_ = 0;
        else if (!deadline_) deadline_ = now + recovery_budget;
        return true;
    }

    [[nodiscard]] std::optional<WindowOperation> request(BindingId binding, WindowAction action) noexcept {
        if (!binding || operation_) return std::nullopt;
        const bool allowed = (accepts(binding) &&
            ((state_ == RuntimeState::binding && action == WindowAction::attach) ||
             (state_ == RuntimeState::suspended && action == WindowAction::cancel))) ||
            (state_ == RuntimeState::recovering && binding == retiring_ && action == WindowAction::detach);
        if (!allowed) return std::nullopt;
        operation_ = WindowOperation{binding, ++last_operation_, action};
        return operation_;
    }

    bool confirm(WindowOperation operation) noexcept {
        if (!awaiting_window() || operation_ != operation) return false;
        confirmed_ = true;
        return true;
    }

    [[nodiscard]] WindowOperation retire_window(BindingId binding) noexcept {
        return {binding, ++last_operation_, WindowAction::detach};
    }

private:
    RuntimeState state_{RuntimeState::waiting_for_target};
    RuntimeTime deadline_{};
    BindingId binding_{}, retiring_{}, last_binding_{};
    std::uint64_t last_operation_{};
    std::optional<WindowOperation> operation_;
    bool confirmed_{};
};

} // namespace nfs::game
