#pragma once

#include "core/settings.hpp"
#include "gui/widgets.hpp"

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

// Uses the caller's current ImGui context and never owns a window or graphics device.
class Gui {
public:
    explicit Gui(Settings settings = {}) : settings_(settings) {}
    void init(const std::filesystem::path& fonts, Log& log);
    void configure(ImVec2 display_size, float dpi_scale);
    // Starts the ImGui frame after the caller has fed input and prepared its renderer.
    void begin_frame(float seconds, bool reduced_motion);
    void draw(ImTextureID blurred_scene = ImTextureID_Invalid, bool effects = true);
    [[nodiscard]] bool take_close_request();
    void toggle();
    void set_visible(bool visible);
    void hide_immediately();
    void cancel_input();
    void center();
    void watch(WidgetObserver observer) { observer_ = observer; }
    [[nodiscard]] bool visible() const { return visible_; }
    [[nodiscard]] float visibility() const { return visibility_.value(); }
    [[nodiscard]] bool needs_blur() const;
    [[nodiscard]] Settings& settings() { return settings_; }
    [[nodiscard]] const Settings& settings() const { return settings_; }
    [[nodiscard]] const PreviewState& preview() const { return preview_; }
    [[nodiscard]] Rgba accent() const { return theme_.accent; }
    [[nodiscard]] std::size_t animation_tracks() const { return animations_.size(); }
    [[nodiscard]] ImVec4 panel_rect() const { return panel_; }

private:
    struct Drag {
        ImVec2 origin;
        ImVec2 pointer;
        ImVec2 offset{};
    };

    void draw_chrome(ImVec2 min, ImVec2 max, ImTextureID blurred_scene, bool effects) const;
    void draw_general(Widgets& widgets);
    void draw_hotkey(ImVec2 position, bool outline) const;
    [[nodiscard]] const char* hotkey_text(char (&storage)[8]) const;

    Settings settings_;
    PreviewState preview_;
    Theme theme_;
    Animations animations_;
    Transition visibility_;
    HueClock accent_clock_, preview_clock_;
    ColorEditor accent_editor_, preview_editor_;
    WidgetObserver observer_;
    ImGuiID content_scrollbar_{};
    ImVec2 display_size_{};
    std::optional<Drag> drag_;
    ImVec4 panel_{};
    float scale_edit_{1.0f};
    std::size_t category_{}, page_{};
    bool visible_{true};
    bool cancel_pending_{};
    bool recenter_pending_{};
    bool close_requested_{};
    bool editing_scale_{};
};

} // namespace nfs::gui
