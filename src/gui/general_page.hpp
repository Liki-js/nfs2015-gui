#pragma once

#include "settings.hpp"
#include "widgets.hpp"

#include <optional>

namespace nfs::gui {

struct PreviewState {
    bool checkbox{true};
    float test_float{58.0f};
    int test_integer{4};
    ColorSetting color{rgb8(164, 170, 255, 194)};
    int selection{};
    unsigned actions{};
};

class GeneralPage {
public:
    void advance(float seconds);
    void cancel_input();
    [[nodiscard]] Settings draw(Widgets& widgets, const Theme& theme, const Settings& current,
                                const HueClock& accent_clock);
    [[nodiscard]] const PreviewState& preview() const { return preview_; }

private:
    PreviewState preview_;
    HueClock preview_clock_;
    ColorEditor accent_editor_, preview_editor_;
    std::optional<float> scale_edit_;
};

} // namespace nfs::gui
