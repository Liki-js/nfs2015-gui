#include "general_page.hpp"

namespace nfs::gui {

void GeneralPage::advance(float seconds) {
    preview_clock_.advance(seconds, preview_.color.rate);
}

void GeneralPage::cancel_input() {
    scale_edit_.reset();
    accent_editor_.hex_active = false;
    preview_editor_.hex_active = false;
}

Settings GeneralPage::draw(Widgets& widgets, const Theme& t, const Settings& current,
                           const HueClock& accent_clock) {
    t.push_text(TextRole::title);
    ImGui::TextUnformatted("UI Preview");
    ImGui::PopFont();
    widgets.separator();

    widgets.checkbox("Test checkbox", preview_.checkbox);
    widgets.slider("Test float slider", preview_.test_float, 0.0f, 100.0f, "%.1f%%");
    widgets.slider("Test integer slider", preview_.test_integer, 0, 12);
    const auto color_row = [&](const char* name, const char* editor_label, ColorSetting& setting,
                               const HueClock& clock, ColorEditor& editor, bool individual) {
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - t.px(t.m.swatch);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::SameLine(right);
        widgets.color(editor_label, setting, clock, editor, individual);
    };
    color_row("Test color", "Edit test color", preview_.color, preview_clock_, preview_editor_, true);

    constexpr const char* options[] = {"Option 1", "Option 2", "Option 3", "Option 4"};
    widgets.combo("Test combo box", preview_.selection, options);
    if (widgets.button("Test button", ButtonVariant::primary)) ++preview_.actions;
    widgets.tooltip("Increment a local counter.");
    if (preview_.actions != 0) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        t.push_text(TextRole::secondary);
        ImGui::TextColored(vector(t.p.secondary), "Pressed %u", preview_.actions);
        ImGui::PopFont();
    }

    Settings edited = current;
    widgets.separator();
    t.push_text(TextRole::section);
    ImGui::TextColored(vector(t.p.secondary), "%s", "Appearance");
    ImGui::PopFont();
    const auto slider = [&](const char* label, float& value, SettingRange range, const char* format) {
        return widgets.slider(label, value, range.min, range.max, format);
    };
    slider("Background blur", edited.blur, setting_limits::blur, "%.0f%%");
    slider("Menu opacity", edited.opacity, setting_limits::opacity, "%.0f%%");
    color_row("Accent color", "Edit accent color", edited.accent, accent_clock, accent_editor_, false);
    widgets.checkbox("Animated RGB", edited.accent.animated);
    if (edited.accent.animated) slider("RGB speed", edited.accent.rate, setting_limits::rgb_rate, "%.2f Hz");
    slider("Animation speed", edited.animation_speed, setting_limits::animation_speed, "%.2fx");

    // Keep the target geometry fixed while the slider is under the pointer.
    float scale = scale_edit_.value_or(current.scale);
    const bool changed = slider("Interface scale", scale, setting_limits::scale, "%.2fx");
    if (ImGui::IsItemActive()) {
        scale_edit_ = scale;
    } else {
        if (changed || (scale_edit_ && ImGui::IsItemDeactivatedAfterEdit())) edited.scale = scale;
        scale_edit_.reset();
    }
    widgets.tooltip("Adjusts the automatic interface size. Small windows may limit the result.");
    return edited;
}

} // namespace nfs::gui
