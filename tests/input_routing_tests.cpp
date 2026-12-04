#include "input_queue.hpp"
#include "input_router.hpp"

#include <barrier>
#include <iostream>
#include <latch>
#include <stdexcept>
#include <thread>

namespace {

using namespace nfs::input;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void legacy_sequences() {
    constexpr std::size_t w = 87, a = 65, insert = 45;
    for (unsigned changes = 0; changes < 64; ++changes) {
        InputRouter router;
        require(!router.legacy_key({.slot=w, .down=true}, false, true).consume, "Game make was consumed");
        require(router.legacy_key({.slot=a, .down=true}, true, true).action == KeyAction::menu,
                "Fresh menu make was not routed to the GUI");
        bool open = true;
        for (unsigned bit = 0; bit < 6; ++bit) {
            if (changes & (1u << bit)) {
                router.cancel_menu();
                open = !open;
            }
            const auto repeat = router.legacy_key({.slot=w, .down=true, .repeat=bit % 2 == 0}, open, true);
            require(repeat.consume == open && repeat.action == KeyAction::none,
                    "A gameplay repeat changed ownership or reached a widget");
        }
        require(!router.legacy_key({.slot=w}, open, true).consume, "Gameplay break was lost");
        const auto menu_break = router.legacy_key({.slot=a}, open, true);
        require(menu_break.consume && (menu_break.action == KeyAction::menu) == (changes == 0),
                "A cancelled key was restored, or its break escaped");
        require(!router.legacy_key({.slot=a}, open, true).consume, "An unmatched break was captured");
    }

    InputRouter router;
    require(router.legacy_key({.slot=insert, .down=true, .toggle=true}, false, true).action == KeyAction::toggle,
            "First hotkey make did not toggle");
    router.cancel_menu();
    require(router.legacy_key({.slot=insert, .down=true, .toggle=true}, true, true).action == KeyAction::none,
            "Duplicate hotkey reopened the menu");
    require(router.legacy_key({.slot=insert}, false, true).consume, "Hotkey break reached the game");
    require(router.legacy_key({.slot=w, .down=true, .repeat=true}, true, true).consume &&
            !router.legacy_key({.slot=w}, true, true).consume, "A previously unobserved repeat stole the game break");
    require(router.legacy_key({.slot=a, .down=true}, true, true).consume, "Menu capture precondition failed");
    router.pass_through();
    require(!router.legacy_key({.slot=a}, false, false).consume, "Passive input filtered a break");
    require(!router.legacy_key({.slot=insert, .down=true, .toggle=true}, false, false).consume,
            "Disabled input filtered a hotkey");
    router.lose_focus();
    require(router.legacy_key({.slot=insert, .down=true, .toggle=true}, false, true).action == KeyAction::toggle,
            "After focus reset, a new hotkey inherited the previous owner");
}

void saturated_raw_keyboard() {
    InputRouter router;
    const auto raw = [&](std::uintptr_t device, unsigned code, bool down, bool open, bool uncertain = false) {
        const unsigned key = code == 0x11 ? 'W' : 'A';
        return router.raw_key({device, code, key, down}, open, false, false, uncertain);
    };
    for (std::uintptr_t device = 1; device < 257; ++device) {
        // Keep both a GUI-owned and game-owned pair in the full table.
        require(raw(device, 0x1e, true, device == 1) == (device == 1), "Could not fill the raw table");
    }
    require(!raw(257, 0x11, true, true), "The overflowed make did not pass through");
    require(raw(1, 0x1e, false, true), "Saturation lost an existing menu pair");
    require(!raw(2, 0x1e, false, true), "Saturation lost an existing game pair");
    require(!raw(257, 0x11, true, true), "Freeing a slot promoted the game repeat to the menu");
    router.cancel_menu();
    require(!raw(257, 0x11, true, true) && !raw(257, 0x11, false, true),
            "Reopening after saturation lost the gameplay break");
    router.lose_focus();
    require(raw(257, 0x11, true, true) && raw(257, 0x11, false, true),
            "Raw routing did not recover after focus reset");

    // On reattach, one device can have an unobserved W down while a newly
    // tracked device uses the same VK. Their breaks belong to different owners.
    require(raw(258, 0x11, true, true), "Second keyboard did not capture a fresh make");
    require(raw(257, 0x11, true, true, true), "An uncertain repeat was not filtered");
    require(!raw(257, 0x11, false, true, true) && raw(258, 0x11, false, true),
            "The tracked VK incorrectly took ownership of another device's break");
    require(!router.raw_key({257, 0x52, 45, true}, false, true, false, true) &&
            !router.raw_key({257, 0x52, 45, false}, true, true, false, true),
            "A shortcut took over an ambiguous press after reattach");
}

void pointer_sequences() {
    InputRouter router;
    constexpr unsigned left = 1, right = 2;
    require(!router.pointer({.down=left}, false).consume, "Closed menu captured a mouse make");
    const auto duplicate_game = router.pointer({.down=left}, true);
    require(duplicate_game.consume && !duplicate_game.menu_down &&
            !router.pointer({.up=left}, true).consume, "Game mouse pair changed owner on opening");
    const auto press = router.pointer({.down=left}, true);
    require(press.consume && press.menu_down == left, "GUI did not capture a fresh mouse make");
    router.cancel_menu();
    const auto held = router.pointer({.down=left}, true);
    require(held.consume && held.menu_down == 0 && !router.menu_button_held(), "Held mouse button restarted a drag");
    require(router.pointer({.up=left}, false).consume, "Cancelled GUI release changed owner");
    require(router.pointer({.down=left}, true).menu_down == left, "A fresh make did not recover after cancel");
    router.pass_through();
    require(!router.pointer({.up=left}, false).consume, "A button was filtered while passive");

    const auto raw = [&](unsigned down, unsigned up, bool open, std::uintptr_t device = 1) {
        return router.pointer({.down=down, .up=up, .device=device, .raw=true}, open);
    };
    require(!raw(right, 0, false).consume && raw(left, 0, true).menu_down == left, "Mixed packet setup failed");
    const auto duplicate = raw(left, right, true);
    require(!duplicate.consume && duplicate.menu_down == 0 && duplicate.menu_up == 0 && router.menu_button_held(),
            "Mixed packet lost a game break or completed a GUI drag without an up");
    const auto shared_up = raw(0, left, true);
    require(!shared_up.consume && shared_up.menu_up == left && !router.menu_button_held(),
            "Shared MouseUp did not reach both recipients");
    require(!raw(right, 0, false).consume && raw(left, 0, true).menu_down == left, "Mixed release setup failed");
    const auto mixed_up = raw(0, left | right, true);
    require(!mixed_up.consume && mixed_up.menu_up == left && !router.menu_button_held(),
            "Indivisible mixed release stuck a GUI button or suppressed the game release");

    require(raw(left, 0, true, 1).menu_down == left && raw(left, 0, true, 2).menu_down == 0 &&
            raw(0, left, true, 1).menu_up == 0 && raw(0, left, true, 2).menu_up == left,
            "An early release on one mouse ended the other mouse's active gesture");
    require(!raw(left, left, true).consume && !raw(0, left, true).consume,
            "An ambiguous raw packet swallowed a possible game release");

    for (std::uintptr_t device = 1; device < 17; ++device) {
        require(!raw(left, 0, false, device).consume, "Could not fill passive raw mouse slots");
    }
    require(!raw(left, 0, true, 17).consume && !raw(0, left, true, 1).consume &&
            !raw(left, 0, true, 17).consume && !raw(0, left, true, 17).consume,
            "Raw mouse saturation promoted a forwarded press");
}

void queue_generations() {
    InputQueue queue;
    queue.set_enabled(true);
    queue.set_open(true);
    const Event sequence[]{
        {.kind=EventKind::move, .x=1}, {.kind=EventKind::move, .x=2},
        {.kind=EventKind::button, .pressed=true}, {.kind=EventKind::move, .x=3},
        {.kind=EventKind::wheel, .y=1},
    };
    const auto geometry = queue.geometry();
    require(queue.push(sequence, geometry), "A short packet overflowed");
    InputBatch old;
    require(queue.take(old, geometry), "A stable geometry could not be sampled");
    require(old.count == 4 && old.events[0].x == 2 && old.events[1].kind == EventKind::button &&
            old.events[2].x == 3 && old.events[3].kind == EventKind::wheel,
            "Motion coalescing changed the order of native pointer actions");

    std::array<Event, InputBatch::capacity - 1> backlog;
    backlog.fill({.kind=EventKind::text, .value='x'});
    require(queue.push(backlog, geometry), "Overflow precondition failed");
    const Event release[]{ {.kind=EventKind::move, .x=99}, {.kind=EventKind::button} };
    require(!queue.push(release, geometry), "A partial logical packet survived overflow");
    require(InputQueue::open(queue.generation()) && queue.generation() != old.generation,
            "Overflow failed to invalidate a taken batch inside an open menu");
    const Event fresh{.kind=EventKind::key, .value=65, .pressed=true};
    require(queue.push(std::span{&fresh, 1}, geometry), "New input could not follow a reset");
    InputBatch next;
    require(queue.take(next, geometry), "Queue overflow changed the geometry");
    require(next.count == 1 && next.events[0].kind == EventKind::key && next.generation == queue.generation(),
            "An old packet or its fragment leaked across the barrier");
    queue.set_open(false);
    require(!InputQueue::open(queue.generation()) && queue.generation() != next.generation,
            "Closing the menu did not revoke the delivery generation");
}

void concurrent_reset_after_take() {
    constexpr unsigned rounds = 512;
    InputQueue queue;
    queue.set_enabled(true);
    queue.set_open(true);
    std::barrier exchanged(2);
    bool producer_ok = true;
    bool consumer_ok = true;
    std::jthread producer([&] {
        std::array<Event, InputBatch::capacity + 1> backlog;
        backlog.fill({.kind=EventKind::text, .value='x'});
        for (unsigned index = 1; index <= rounds; ++index) {
            const Event event{.kind=EventKind::button, .value=index, .pressed=true};
            producer_ok &= queue.push(std::span{&event, 1}, queue.geometry());
            exchanged.arrive_and_wait();
            exchanged.arrive_and_wait();
            producer_ok &= !queue.push(backlog, queue.geometry());
            exchanged.arrive_and_wait();
        }
    });
    InputBatch taken;
    for (unsigned index = 1; index <= rounds; ++index) {
        exchanged.arrive_and_wait();
        consumer_ok &= queue.take(taken, queue.geometry());
        consumer_ok &= taken.count == 1 && taken.events[0].value == index;
        exchanged.arrive_and_wait();
        exchanged.arrive_and_wait();
        const auto reset = queue.generation();
        consumer_ok &= InputQueue::open(reset) && reset != taken.generation;
    }
    producer.join();
    require(producer_ok && consumer_ok, "Concurrent drain retained a generation or dropped fresh input");
}

void commit_order() {
    InputQueue queue;
    queue.set_enabled(true);
    queue.set_open(true);
    const auto first = queue.generation();
    std::atomic_int committed_value{};
    int observed_value{};
    Generation after_publication{};
    std::latch started(1), reset_requested(1);
    std::jthread window([&] {
        started.wait();
        reset_requested.count_down();
        queue.geometry_changed();
        after_publication = queue.generation();
        observed_value = committed_value.load();
    });
    const bool published = queue.commit(first, [&]() noexcept {
        started.count_down();
        // Force a reset request while the publication is in progress.
        reset_requested.wait();
        committed_value = 1;
    });
    if (!published) started.count_down();
    window.join();
    require(published && observed_value == 1 && after_publication != first && InputQueue::open(after_publication),
            "A reset failed to order with an already admitted publication");
    require(!queue.commit(first, [&]() noexcept { committed_value = 2; }) && committed_value == 1,
            "A stale action changed data after the reset completed");

    queue.set_open(true);
    const auto retired = queue.generation();
    queue.set_enabled(false);
    queue.set_enabled(true);
    queue.set_open(true);
    const auto fresh = queue.generation();
    require(!queue.close_if_current(retired) &&
            !queue.commit(retired, [&]() noexcept { committed_value = 3; }) &&
            queue.commit(fresh, [&]() noexcept { committed_value = 4; }) && committed_value == 4,
            "Re-authorization exposed a retired generation or rejected a fresh action");
    require(queue.close_if_current(fresh) && !queue.close_if_current(fresh), "Close did not revoke its own generation");
}

void target_availability() {
    InputQueue queue;
    queue.set_enabled(true);
    queue.set_open(true);
    const auto before = queue.generation();
    const auto geometry = queue.geometry();
    require(queue.set_target_available(false) && !queue.set_target_available(false),
            "Changing target availability did not publish exactly once");
    queue.set_open(true);
    require(!InputQueue::open(queue.generation()) && !InputQueue::enabled(queue.generation()) &&
            !queue.commit(before, []() noexcept {}) && queue.geometry() != geometry,
            "An unusable render target admitted menu input or a stale publication");
    queue.set_enabled(false);
    require(queue.set_target_available(true) && !InputQueue::enabled(queue.generation()),
            "Restoring graphics overrode the runtime revocation");
    require(queue.set_target_available(false), "Could not withdraw the graphics target again");
    queue.set_enabled(true);
    require(!InputQueue::enabled(queue.generation()), "Authorizing the runtime overrode graphics suspension");
    require(queue.set_target_available(true) && InputQueue::enabled(queue.generation()) &&
            !InputQueue::open(queue.generation()), "Restoring a target reopened the old menu");
    queue.set_open(true);
    require(queue.commit(queue.generation(), []() noexcept {}), "The new menu could not publish an action");
}

void geometry_order() {
    InputQueue queue;
    queue.set_enabled(true);
    queue.set_open(true);
    const auto observed = queue.geometry();
    const Event press[]{ {.kind=EventKind::move, .x=100, .y=200}, {.kind=EventKind::button, .pressed=true} };
    require(queue.push(press, observed), "Could not queue the old geometry packet");
    InputBatch old;
    require(queue.take(old, observed) && old.count == 2, "Old frame did not receive its packet");
    queue.geometry_changed(); // Window notification before the new back buffer.
    const auto window = queue.geometry();
    require(!queue.take(old, observed) && old.generation == 0 && !queue.push(press, observed),
            "An old geometry probe or reentrant message passed the revision check");
    require(queue.push(press, window), "Could not queue input during the window transition");
    require(queue.take(old, window, true) && old.count == 0 && old.geometry != window,
            "Back buffer resize admitted events from a partially updated presentation");
    require(!queue.close_for_geometry(window, old.generation) && queue.push(press, old.geometry),
            "Retired geometry could close a newer menu or discourage new events");
    const auto earlier_menu = queue.generation();
    queue.set_open(false);
    queue.set_open(true);
    require(!queue.close_for_geometry(queue.geometry(), earlier_menu) && InputQueue::open(queue.generation()),
            "An old probe closed a newly opened menu on the same geometry");
    queue.geometry_changed(); // A second notification after the back buffer.
    require(!queue.current(old.generation) && !queue.push(press, old.geometry) &&
            queue.close_for_geometry(queue.geometry(), queue.generation()) && !InputQueue::open(queue.generation()),
            "Late notification or unavailable geometry left old input authorized");
}

} // namespace

int main() {
    try {
        legacy_sequences();
        saturated_raw_keyboard();
        pointer_sequences();
        queue_generations();
        concurrent_reset_after_take();
        commit_order();
        target_availability();
        geometry_order();
        std::cout << "Input ownership, pointer packets and queue generations passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
