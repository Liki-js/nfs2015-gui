#pragma once

#include <cstdint>
#include <unordered_map>

namespace nfs::gui {

enum class Easing { linear, in, out, in_out };
float ease(float time, Easing curve);
float smooth(float value, float target, float duration, float seconds);

class Transition {
public:
    void advance(float target, float seconds, float duration, Easing curve);
    [[nodiscard]] float value() const { return current_; }

private:
    float from_{}, target_{}, current_{}, progress_{1.0f};
};

enum class Channel : std::uint8_t { hover, selection, press, fill, popup, tooltip, scroll, indicator_left, indicator_right };

class Animations {
public:
    void begin(float seconds, float speed, bool snap = false);
    float follow(unsigned id, Channel channel, float target, float duration, float initial);
    [[nodiscard]] float seconds() const { return seconds_; }
    [[nodiscard]] std::size_t size() const { return tracks_.size(); }

private:
    struct Track { float value; std::uint64_t frame; double seen; };
    std::unordered_map<std::uint64_t, Track> tracks_;
    float seconds_{};
    std::uint64_t frame_{};
    double elapsed_{}, next_cleanup_{1.0};
    bool snap_{};
};

} // namespace nfs::gui
