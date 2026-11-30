#include "frame_rate.hpp"

namespace nfs::features {
namespace {

using namespace std::chrono_literals;
constexpr auto sample_period = 500ms;
constexpr auto maximum_gap = 2s;

bool expired(FrameRateClock::time_point measured, FrameRateClock::time_point now) noexcept {
    return measured <= FrameRateClock::time_point::max() - maximum_gap && now >= measured + maximum_gap;
}

} // namespace

FrameRateReading FrameRate::read(FrameRateClock::time_point now) const noexcept {
    try {
        const auto snapshot = source_.snapshot();
        if (const auto* status = std::get_if<FrameRateStatus>(&snapshot)) return *status;

        const auto& sample = std::get<FrameRateSample>(snapshot);
        if (!sample.intervals || sample.elapsed <= FrameRateClock::duration::zero() || now < sample.measured_at) {
            return FrameRateStatus::error;
        }
        if (expired(sample.measured_at, now)) return FrameRateStatus::stale;
        return AvailableFrameRate{static_cast<double>(sample.intervals) /
                                  std::chrono::duration<double>(sample.elapsed).count()};
    } catch (...) {
        return FrameRateStatus::error;
    }
}

void PresentFrameRateSource::begin_session() noexcept {
    session_ = ++last_session_;
    reset_window(FrameRateStatus::waiting);
}

void PresentFrameRateSource::end_session() noexcept {
    session_.reset();
    reset_window(FrameRateStatus::unavailable);
}

void PresentFrameRateSource::record(Session session, FrameRateClock::time_point completed) noexcept {
    if (session_ != session) return;
    if (last_present_) {
        if (completed == *last_present_) return;
        if (completed < *last_present_) {
            reset_window(FrameRateStatus::error);
            return;
        }
    }
    if (!last_present_ || expired(*last_present_, completed)) {
        if (!last_present_ && std::holds_alternative<FrameRateStatus>(latest_)) latest_ = FrameRateStatus::waiting;
        last_present_ = completed;
        window_start_ = completed;
        intervals_ = 0;
        return;
    }

    last_present_ = completed;
    ++intervals_;
    const auto elapsed = completed - window_start_;
    if (elapsed >= sample_period) {
        latest_ = FrameRateSample{intervals_, elapsed, completed};
        window_start_ = completed;
        intervals_ = 0;
    }
}

void PresentFrameRateSource::interrupt(Session session, FrameRateStatus status) noexcept {
    if (session_ == session) reset_window(status);
}

void PresentFrameRateSource::pause(Session session) noexcept {
    if (session_ != session) return;
    last_present_.reset();
    intervals_ = 0;
    if (!std::holds_alternative<FrameRateSample>(latest_)) latest_ = FrameRateStatus::unavailable;
}

void PresentFrameRateSource::reset_window(FrameRateStatus status) noexcept {
    last_present_.reset();
    intervals_ = 0;
    latest_ = status;
}

} // namespace nfs::features
