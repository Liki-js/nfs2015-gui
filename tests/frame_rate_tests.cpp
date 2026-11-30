#include "frame_rate.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

using namespace std::chrono_literals;
using namespace nfs::features;

void require(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
}

bool has_status(const FrameRateReading& reading, FrameRateStatus expected) {
    const auto* status = std::get_if<FrameRateStatus>(&reading);
    return status && *status == expected;
}

double fps(const FrameRateReading& reading) {
    return std::get<AvailableFrameRate>(reading).fps;
}

void record_half_second(PresentFrameRateSource& source, PresentFrameRateSource::Session session,
                        FrameRateClock::time_point start, int intervals) {
    const auto span = std::chrono::duration_cast<FrameRateClock::duration>(500ms);
    for (int i = 0; i <= intervals; ++i) source.record(session, start + span * i / intervals);
}

void windows_and_freshness() {
    PresentFrameRateSource source;
    const FrameRate feature(source);
    const FrameRateClock::time_point start(10s);
    require(!source.session() && has_status(feature.read(start), FrameRateStatus::unavailable),
            "A source without a session must be unavailable");
    source.begin_session();
    const auto session = source.session().value();
    require(has_status(feature.read(start), FrameRateStatus::waiting), "A new session must await its first sample");
    source.record(session, start);
    require(has_status(feature.read(start), FrameRateStatus::waiting), "One presentation does not establish a rate");
    record_half_second(source, session, start, 30);
    const auto first = feature.read(start + 500ms);
    require(fps(first) == 60.0, "Expected exactly 30 intervals in half a second");
    record_half_second(source, session, start + 500ms, 60);
    require(fps(feature.read(start + 1s)) == 120.0 && fps(first) == 60.0,
            "A new publication changed a prior snapshot or double-counted a window boundary");
    require(fps(feature.read(start + 2999ms)) == 120.0 && has_status(feature.read(start + 3s), FrameRateStatus::stale),
            "The last sample did not become stale at the expiry boundary");

    source.record(session, start + 3s);
    source.record(session, start + 3100ms);
    require(has_status(feature.read(start + 3100ms), FrameRateStatus::stale),
            "A resume replaced stale data before a complete fresh window");
    source.record(session, start + 3210ms);
    source.record(session, start + 3550ms);
    require(std::abs(fps(feature.read(start + 3550ms)) - 3.0 / 0.55) < 1e-9,
            "The rate must use measured elapsed time and exclude the multi-second pause");

    source.record(session, start + 3500ms);
    require(has_status(feature.read(start + 3550ms), FrameRateStatus::error), "A backwards timestamp must report an error");
    record_half_second(source, session, start + 3500ms, 24);
    require(fps(feature.read(start + 4s)) == 48.0, "The source could not recover from a timestamp error");
}

void session_lifecycle() {
    PresentFrameRateSource source;
    const FrameRate feature(source);
    const FrameRateClock::time_point start(20s);
    source.begin_session();
    const auto first = source.session().value();
    record_half_second(source, first, start, 20);
    require(fps(feature.read(start + 500ms)) == 40.0, "The first session did not publish a value");

    source.end_session();
    record_half_second(source, first, start + 1s, 60);
    require(!source.session() && has_status(feature.read(start + 1500ms), FrameRateStatus::unavailable),
            "Late completions revived a retired session");
    source.begin_session();
    const auto second = source.session().value();
    require(first != second && has_status(feature.read(start + 1500ms), FrameRateStatus::waiting),
            "A replacement session reused its previous data or token");
    record_half_second(source, second, start + 2s, 30);
    source.record(first, start + 3s);
    source.interrupt(first, FrameRateStatus::error);
    require(fps(feature.read(start + 3s)) == 60.0, "A late completion or error affected the replacement session");

    source.interrupt(second, FrameRateStatus::unavailable);
    require(has_status(feature.read(start + 3s), FrameRateStatus::unavailable), "An interruption retained an old reading");
    source.record(second, start + 3s);
    require(has_status(feature.read(start + 3s), FrameRateStatus::waiting), "A resumed source did not wait for a fresh window");
    source.interrupt(second, FrameRateStatus::error);
    require(has_status(feature.read(start + 3s), FrameRateStatus::error), "A capture failure did not publish Error");
    record_half_second(source, second, start + 3500ms, 45);
    require(fps(feature.read(start + 4s)) == 90.0, "A failed capture prevented future samples");

    source.pause(first);
    source.pause(second);
    require(source.session() == second && fps(feature.read(start + 5s)) == 90.0 &&
            has_status(feature.read(start + 6s), FrameRateStatus::stale),
            "Occlusion reset the valid session or discarded its last sample");
    source.record(second, start + 6100ms);
    require(has_status(feature.read(start + 6100ms), FrameRateStatus::stale),
            "The first visible presentation improperly made the stale rate current");
    record_half_second(source, second, start + 6100ms, 30);
    require(fps(feature.read(start + 6600ms)) == 60.0 && source.session() == second,
            "Resuming counted an occluded interval or replaced the FPS session");
}

class StubSource final : public FrameRateSource {
public:
    [[nodiscard]] FrameRateSnapshot snapshot() const override {
        if (fail) throw std::runtime_error("Source failure");
        return data;
    }
    FrameRateSnapshot data{FrameRateStatus::waiting};
    bool fail{};
};

void source_contract() {
    StubSource source;
    const FrameRate feature(source);
    const FrameRateClock::time_point now(30s);
    source.data = FrameRateSample{40, 500ms, now};
    require(fps(feature.read(now)) == 80.0, "A valid replacement source must produce the same rate");
    source.data = FrameRateSample{0, 500ms, now};
    require(has_status(feature.read(now), FrameRateStatus::error), "An invalid count was rendered as a numeric zero");
    for (const auto elapsed : {0ms, -1ms}) {
        source.data = FrameRateSample{40, elapsed, now};
        require(has_status(feature.read(now), FrameRateStatus::error), "A nonpositive duration must be rejected");
    }
    source.data = FrameRateSample{40, 500ms, now + 1ms};
    require(has_status(feature.read(now), FrameRateStatus::error), "A sample timestamp in the future must be rejected");
    source.data = FrameRateSample{40, 500ms, FrameRateClock::time_point::min()};
    require(has_status(feature.read(FrameRateClock::time_point::max()), FrameRateStatus::stale),
            "An expired timestamp overflowed its age calculation");
    source.data = FrameRateSample{40, 500ms, FrameRateClock::time_point::max()};
    require(fps(feature.read(FrameRateClock::time_point::max())) == 80.0, "A near-limit timestamp overflowed its expiry");
    source.fail = true;
    require(has_status(feature.read(now), FrameRateStatus::error), "A throwing source escaped the feature boundary");
    source.fail = false;
    source.data = FrameRateSample{40, 500ms, now};
    require(fps(feature.read(now)) == 80.0, "A source exception prevented recovery");
}

} // namespace

int main() {
    try {
        windows_and_freshness();
        session_lifecycle();
        source_contract();
        std::cout << "Frame rate cadence, freshness, session retirement and source isolation passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
