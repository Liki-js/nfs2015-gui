#pragma once

#include "frame_rate_reading.hpp"

#include <chrono>
#include <cstdint>
#include <optional>

namespace nfs::features {

using FrameRateClock = std::chrono::steady_clock;

struct FrameRateSample {
    unsigned intervals;
    FrameRateClock::duration elapsed;
    FrameRateClock::time_point measured_at;
};

using FrameRateSnapshot = std::variant<FrameRateStatus, FrameRateSample>;

class FrameRateSource {
public:
    virtual ~FrameRateSource() = default;
    // Copy the latest complete snapshot on the owner's thread.
    [[nodiscard]] virtual FrameRateSnapshot snapshot() const = 0;
};

class FrameRate {
public:
    explicit FrameRate(const FrameRateSource& source) : source_(source) {}
    [[nodiscard]] FrameRateReading read(FrameRateClock::time_point now) const noexcept;

private:
    const FrameRateSource& source_;
};

// The caller serializes recording, session changes and snapshot reads.
class PresentFrameRateSource final : public FrameRateSource {
public:
    using Session = std::uint64_t;

    void begin_session() noexcept;
    void end_session() noexcept;
    [[nodiscard]] std::optional<Session> session() const noexcept { return session_; }
    void record(Session session, FrameRateClock::time_point completed) noexcept;
    void pause(Session session) noexcept;
    void interrupt(Session session, FrameRateStatus status) noexcept;
    [[nodiscard]] FrameRateSnapshot snapshot() const noexcept override { return latest_; }

private:
    void reset_window(FrameRateStatus status) noexcept;

    Session last_session_{};
    std::optional<Session> session_;
    std::optional<FrameRateClock::time_point> last_present_;
    FrameRateClock::time_point window_start_{};
    unsigned intervals_{};
    FrameRateSnapshot latest_{FrameRateStatus::unavailable};
};

} // namespace nfs::features
