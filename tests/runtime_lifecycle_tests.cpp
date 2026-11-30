#include "present_call.hpp"
#include "runtime_lifecycle.hpp"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {

using namespace nfs::game;
using enum RuntimeState;

void require(bool condition, const char* failure) {
    if (!condition) throw std::runtime_error(failure);
}

void transition_graph() {
    constexpr std::array states{waiting_for_target, binding, ready, suspended, recovering, disabled};
    constexpr bool expected[6][6]{
        {false, true,  false, false, false, true},
        {true,  false, true,  false, true,  true},
        {true,  false, false, true,  true,  true},
        {true,  false, true,  false, true,  true},
        {true,  true,  false, false, false, true},
        {false, false, false, false, false, false},
    };
    for (std::size_t from = 0; from < states.size(); ++from) {
        for (std::size_t to = 0; to < states.size(); ++to) {
            require(RuntimeLifecycle::allows(states[from], states[to]) == expected[from][to], "Unexpected lifecycle edge");
        }
    }
}

void acknowledge_attach(RuntimeLifecycle& lifecycle, RuntimeTime now) {
    require(!lifecycle.transition(ready, now), "Input was enabled before the window acknowledged attach");
    const auto attach = lifecycle.request(lifecycle.binding(), WindowAction::attach).value();
    require(lifecycle.confirm(attach) && lifecycle.transition(ready, now), "An acknowledged bind did not become Ready");
}

void generations_and_deadlines() {
    RuntimeLifecycle lifecycle;
    require(!lifecycle.binding() && lifecycle.transition(binding, 10), "Cannot bind the first target");
    const auto initial = lifecycle.binding();
    acknowledge_attach(lifecycle, 20);
    require(lifecycle.transition(suspended, 30), "Could not suspend an active target");
    const auto a = lifecycle.request(initial, WindowAction::cancel).value();
    require(!lifecycle.request(initial, WindowAction::cancel) && lifecycle.operation() == a,
            "A retry allocated a new operation ID");
    require(lifecycle.confirm(a) && lifecycle.transition(ready, 40), "The first cancellation could not resume");

    require(lifecycle.transition(suspended, 50), "Could not suspend a second time");
    const auto b = lifecycle.request(initial, WindowAction::cancel).value();
    require(b.binding == a.binding && b.id != a.id && !lifecycle.confirm(a) && lifecycle.awaiting_window() &&
            !lifecycle.transition(ready, 60), "A repeat of A confirmed the pending cancellation B");
    require(lifecycle.accepts(initial), "Input suspension retired the still valid frame source");
    const auto expires = lifecycle.deadline();
    require(lifecycle.transition(recovering, 70) && lifecycle.deadline() == expires && !lifecycle.accepts(initial),
            "Recovering retained a live generation or restarted the deadline");
    const auto detach = lifecycle.request(initial, WindowAction::detach).value();
    require(!lifecycle.confirm(b) && !lifecycle.transition(binding, 80), "Recovery ignored pending window cleanup");
    require(lifecycle.confirm(detach) && lifecycle.transition(binding, 90) && !lifecycle.accepts(initial),
            "Retired Present ticket was accepted by a replacement target");
    require(lifecycle.deadline() == expires, "A failed rebind can extend recovery forever");
    const auto late = lifecycle.request(lifecycle.binding(), WindowAction::attach).value();
    require(lifecycle.confirm(late) && !lifecycle.transition(ready, expires) && lifecycle.transition(disabled, expires),
            "A timed-out operation enabled input");
    require(!lifecycle.confirm(late) && !lifecycle.transition(binding, expires + 1), "Disabled was left by a late event");
}

void window_loss() {
    RuntimeLifecycle lifecycle;
    require(lifecycle.transition(binding, 1), "Bind failed");
    const auto attach = lifecycle.request(lifecycle.binding(), WindowAction::attach).value();
    require(lifecycle.transition(waiting_for_target, 2) && !lifecycle.binding() && !lifecycle.deadline(),
            "A destroyed window left an active binding or restart deadline");
    require(lifecycle.transition(binding, 3) && !lifecycle.confirm(attach), "A destroyed window confirmed a new bind");
}

void original_present_isolation() {
    int calls = 0;
    int completions = 0;
    bool inside_prepare = false;
    const auto original = [&] {
        require(!inside_prepare, "A pre-Present scope leaked into the original call");
        ++calls;
        return -17;
    };
    struct PrepareScope {
        bool& active;
        explicit PrepareScope(bool& active) : active(active) { active = true; }
        ~PrepareScope() { active = false; }
    };
    const auto result = call_present([&]() -> std::optional<BindingId> {
        const PrepareScope scope(inside_prepare);
        throw std::runtime_error("Preparation failed");
    }, original, [&](BindingId, int) { ++completions; });
    require(result == -17 && calls == 1 && completions == 0, "A preparation failure changed the original Present");

    const auto second = call_present([&] {
        const PrepareScope scope(inside_prepare);
        return std::optional<BindingId>{42};
    }, original, [&](BindingId ticket, int status) {
        if (ticket == 42 && status == -17) ++completions;
        throw std::runtime_error("Completion failed");
    });
    require(second == -17 && calls == 2 && completions == 1, "A completion failure changed the original return value");
}

} // namespace

int main() {
    try {
        transition_graph();
        generations_and_deadlines();
        window_loss();
        original_present_isolation();
        std::cout << "Lifecycle edges, request replay, deadlines, window loss and original Present passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
