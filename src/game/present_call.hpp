#pragma once

namespace nfs::game {

// Pre- and post-processing own any locks they need within their callbacks.
template<class Prepare, class Present, class Finish>
auto call_present(Prepare prepare, Present present, Finish finish) noexcept {
    using Ticket = decltype(prepare());
    Ticket ticket{};
    try {
        ticket = prepare();
    } catch (...) {
    }
    const auto result = present();
    if (ticket) {
        try {
            finish(*ticket, result);
        } catch (...) {
        }
    }
    return result;
}

} // namespace nfs::game
