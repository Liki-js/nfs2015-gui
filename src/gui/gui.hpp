#pragma once

#include "frame_rate_reading.hpp"
#include "general_page.hpp"
#include "input_validity.hpp"

#include <optional>

namespace nfs::gui {

struct PanelGeometry {
    ImVec2 position;
    ImVec2 size;
};

struct BlurImage {
    ImTextureID texture{ImTextureID_Invalid};
    ImVec2 uv_min;
    ImVec2 uv_max;
};

// Uses the caller's current ImGui context and never owns a window or graphics device.
class Gui {
public:
    explicit Gui(const Settings& settings = {});
    void set_frame_rate(features::FrameRateReading reading) noexcept { frame_rate_ = reading; }
    // Apply a full configuration between frames on the UI thread. Invalid input has no effect.
    [[nodiscard]] bool apply_settings(const Settings& settings);
    void init(const std::filesystem::path& fonts, Log& log);
    void configure_adaptive(Extent layout);
    // Compatibility path for the archived External Overlay.
    void configure(ImVec2 display_size, float dpi_scale);
    // Starts the ImGui frame after the caller has fed input and prepared its renderer.
    void begin_frame(float seconds, bool reduced_motion);
    // Both the scene filter and composition use the same prepared panel.
    [[nodiscard]] PanelGeometry prepare_panel(InputValidity input);
    void draw_prepared(PanelGeometry panel, BlurImage blur, bool effects, InputValidity input);
    void draw(ImTextureID blurred_scene = ImTextureID_Invalid, bool effects = true, InputValidity input = {});
    [[nodiscard]] bool take_close_request();
    void toggle();
    void set_visible(bool visible);
    void hide_immediately();
    void cancel_input();
    void center(InputValidity input = {});
    void watch(WidgetObserver observer) { observer_ = observer; }
    [[nodiscard]] bool visible() const { return visible_; }
    [[nodiscard]] float visibility() const { return visibility_.value(); }
    [[nodiscard]] bool needs_blur() const;
    [[nodiscard]] const Settings& settings() const { return settings_; }
    [[nodiscard]] const PreviewState& preview() const { return general_.preview(); }
    [[nodiscard]] Rgba accent() const { return theme_.accent; }
    [[nodiscard]] std::size_t animation_tracks() const { return animations_.size(); }
    [[nodiscard]] ImVec4 panel_rect() const { return panel_; }

private:
    struct Drag {
        ImVec2 origin;
        ImVec2 pointer;
        ImVec2 offset{};
    };

    [[nodiscard]] bool commit_settings(const Settings& settings);
    void configure_layout(ImVec2 display_size, float scale);
    void set_panel_position(float x, float y, InputValidity input, bool recenter = false);
    void draw_chrome(ImVec2 min, ImVec2 max, BlurImage blur, bool effects) const;
    void draw_general(Widgets& widgets, InputValidity input);
    void draw_frame_rate(Widgets& widgets, InputValidity);
    void draw_hotkey(ImVec2 position, bool outline) const;
    [[nodiscard]] const char* hotkey_text(char (&storage)[8]) const;

    Settings settings_;
    std::optional<features::FrameRateReading> frame_rate_;
    GeneralPage general_;
    Theme theme_;
    Animations animations_;
    Transition visibility_;
    HueClock accent_clock_;
    WidgetObserver observer_;
    ImGuiID content_scrollbar_{};
    float content_scroll_units_{};
    float layout_scale_{1.0f};
    unsigned scroll_restore_layouts_{};
    ImVec2 display_size_{};
    std::optional<Drag> drag_;
    ImVec4 panel_{};
    std::size_t category_{}, page_{};
    bool visible_{true};
    bool adaptive_layout_{};
    bool cancel_pending_{};
    bool recenter_pending_{};
    bool close_requested_{};
};

} // namespace nfs::gui
