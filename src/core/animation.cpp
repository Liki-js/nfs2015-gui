#include "animation.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace nfs::gui {

float ease(float time, Easing curve) {
    const float t = std::clamp(time, 0.0f, 1.0f);
    switch (curve) {
        case Easing::in: return t * t * t;
        case Easing::out: return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        case Easing::in_out: return t * t * (3.0f - 2.0f * t);
        case Easing::linear: return t;
    }
    return t;
}

float smooth(float value, float target, float duration, float seconds) {
    if (duration <= 0.0f || std::abs(value - target) < 0.0005f) return target;
    // A duration represents approximately 98% convergence.
    return std::lerp(value, target, -std::expm1(-4.0f * std::max(0.0f, seconds) / duration));
}

void Transition::advance(float target, float seconds, float duration, Easing curve) {
    if (target != target_) {
        target_ = target;
        from_ = current_;
        progress_ = 0.0f;
    }
    progress_ = duration > 0.0f ? std::min(1.0f, progress_ + seconds / duration) : 1.0f;
    current_ = std::lerp(from_, target_, ease(progress_, curve));
}

void Animations::begin(float seconds, float speed, bool snap) {
    const float bounded = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, 0.1f) : 0.0f;
    seconds_ = bounded * speed;
    snap_ = snap;
    ++frame_;
    elapsed_ += bounded;
    if (elapsed_ >= next_cleanup_) {
        next_cleanup_ = elapsed_ + 1.0;
        std::erase_if(tracks_, [this](const auto& item) { return elapsed_ - item.second.seen > 4.0; });
    }
}

float Animations::follow(unsigned id, Channel channel, float target, float duration, float initial) {
    const auto key = (static_cast<std::uint64_t>(id) << 8) | std::to_underlying(channel);
    auto& track = tracks_.try_emplace(key, Track{initial, frame_, elapsed_}).first->second;
    if (snap_ || duration <= 0) track.value = target;
    if (track.frame != frame_) {
        track.value = smooth(track.value, target, duration, seconds_);
        track.frame = frame_;
        track.seen = elapsed_;
    }
    return track.value;
}

} // namespace nfs::gui
