#pragma once

#include "gui/animation.hpp"
#include "gui/theme.hpp"

#include <array>
#include <span>

namespace nfs::gui {

enum class NavIcon { none, grid };
enum class ButtonVariant { secondary, primary };

struct WidgetObserver {
    void* context{};
    void (*visible_item)(void*, const char*, ImVec2, ImVec2){};
};

struct ColorEditor {
    Rgba previous;
    Rgba hex_original;
    std::array<float, 4> hsv{}, previous_hsv{};
    std::array<float, 4> hex_original_hsv{};
    std::array<char, 64> hex{};
    bool hex_active{};
    int channel_mode{};
    const char* status{};
};

class Widgets {
public:
    Widgets(const Theme& theme, Animations& animation, WidgetObserver observer = {})
        : t_(theme), a_(animation), observer_(observer) {}

    bool nav(const char* label, ImVec2 size, bool selected, bool horizontal, NavIcon icon = NavIcon::none);
    void nav_indicator(ImVec2 min, ImVec2 max);
    bool checkbox(const char* label, bool& value, float width = 0, bool disabled = false);
    bool slider(const char* label, float& value, float min, float max, const char* format = "%.0f");
    bool slider(const char* label, int& value, int min, int max, const char* format = "%d");
    bool combo(const char* label, int& value, std::span<const char* const> options);
    bool button(const char* label, ButtonVariant variant = ButtonVariant::secondary, bool disabled = false);
    void color(const char* label, ColorSetting& value, const HueClock& clock, ColorEditor& editor, bool individual = true);
    void separator() const;
    void tooltip(const char* text);
    void observe(const char* label) const;

private:
    bool scalar(const char* label, double& value, double minimum, double maximum, bool integral, const char* format);
    void swatch(ImVec2 min, ImVec2 max, Rgba color, float hover) const;

    const Theme& t_;
    Animations& a_;
    WidgetObserver observer_;
};

} // namespace nfs::gui
