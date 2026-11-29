#define IMGUI_DEFINE_MATH_OPERATORS
#include "gui/widgets.hpp"

#include "gui/geometry.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace nfs::gui {
namespace {

constexpr auto nav_input = ImGuiButtonFlags_EnableNav;

void text_at(const Theme& theme, ImDrawList& draw, ImVec2 at, Rgba color, const char* label) {
    draw.AddText(at, theme.ink(color), label, ImGui::FindRenderedTextEnd(label));
}

void ellipsis(ImDrawList& draw, ImVec2 min, ImVec2 max, Rgba color, const char* label) {
    if (max.x <= min.x) return;
    ImGui::PushStyleColor(ImGuiCol_Text, vector(color));
    ImGui::RenderTextEllipsis(&draw, min, max, max.x, label, nullptr, nullptr);
    ImGui::PopStyleColor();
}

void focus_ring(const Theme& theme, ImDrawList& draw, ImVec2 min, ImVec2 max) {
    if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) {
        draw.AddRect(min, max, theme.ink(theme.focus()), theme.px(theme.m.field_radius), theme.px(theme.m.border));
    }
}

struct PopupPlacement {
    ImVec2 pos;
    float width, height;
};

bool anchored_popup(const char* name, bool anchor_visible) {
    if (!ImGui::IsPopupOpen(name)) return false;
    if (anchor_visible) return true;
    ImGui::ClosePopupToLevel(GImGui->BeginPopupStack.Size, true);
    return false;
}

PopupPlacement place_popup(const Theme& theme, ImVec2 min, ImVec2 max, float width, float height,
                           bool align_right) {
    const auto& screen = *ImGui::GetMainViewport();
    const float pad = theme.px(theme.m.popup_margin);
    const ImVec2 lower = screen.WorkPos + ImVec2(pad, pad);
    const ImVec2 upper = screen.WorkPos + screen.WorkSize - ImVec2(pad, pad);
    width = std::min(width, std::max(1.0f, upper.x - lower.x));
    height = std::min(height, std::max(1.0f, upper.y - lower.y));
    const float x = std::clamp(align_right ? max.x - width : min.x, lower.x,
                               std::max(lower.x, upper.x - width));
    const float gap = theme.px(theme.m.popup_gap);
    const float below = upper.y - max.y - gap;
    const float above = min.y - lower.y - gap;
    const float y = below >= height || below >= above ? max.y + gap : min.y - gap - height;
    return {{x, std::clamp(y, lower.y, std::max(lower.y, upper.y - height))}, width, height};
}

void draw_grid(const Theme& theme, ImDrawList& draw, ImVec2 center, Rgba color) {
    const float step = theme.px(theme.m.nav_icon * 0.6f);
    for (int row = 0; row < 2; ++row) {
        for (int column = 0; column < 2; ++column) {
            const auto min = center + ImVec2(static_cast<float>(column - 1) * step, static_cast<float>(row - 1) * step);
            const float cell = theme.px(theme.m.nav_icon * 0.4f);
            draw.AddRectFilled(min, min + ImVec2(cell, cell), theme.ink(color), theme.px(0.8f));
        }
    }
}

float bounded_channel(float next, float fallback) {
    return std::isfinite(next) ? std::clamp(next, 0.0f, 1.0f) : fallback;
}

void read_rgb(ColorEditor& editor, Rgba color) {
    float hue = 0, saturation = 0, value = 0;
    ImGui::ColorConvertRGBtoHSV(color.r, color.g, color.b, hue, saturation, value);
    // Hue at zero saturation and saturation at zero value are still choices in the editor.
    if (saturation > 0.00001f) editor.hsv[0] = hue;
    if (value > 0.00001f) editor.hsv[1] = saturation;
    editor.hsv[2] = value;
    editor.hsv[3] = color.a;
}

void write_hsv(ColorEditor& editor, ColorSetting& color, const std::array<float, 4>& edited) {
    for (std::size_t channel = 0; channel < edited.size(); ++channel) {
        editor.hsv[channel] = bounded_channel(edited[channel], editor.hsv[channel]);
    }
    color.base = hsv(editor.hsv[0], editor.hsv[1], editor.hsv[2], editor.hsv[3]);
}

std::optional<Rgba> clipboard_color() {
    const char* text = ImGui::GetClipboardText();
    return parse_hex(text ? text : "");
}

void reject_invalid_hex_shortcut(ColorEditor& editor) {
    if (!editor.hex_active) return;
    const auto& io = ImGui::GetIO();
    ImGuiKey key = ImGuiKey_None;
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V)) key = ImGuiKey_V;
    if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Insert)) key = ImGuiKey_Insert;
    if (key != ImGuiKey_None && !clipboard_color()) {
        // Validate the full payload before InputText can sanitize or truncate it.
        ImGui::SetKeyOwner(key, ImGui::GetID("##invalid-hex"), ImGuiInputFlags_LockThisFrame);
        editor.status = "Invalid HEX";
    }
}

} // namespace

void Widgets::observe(const char* label) const {
    if (observer_.visible_item && ImGui::IsItemVisible()) {
        observer_.visible_item(observer_.context, label, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    }
}

bool Widgets::nav(const char* label, ImVec2 size, bool selected, bool horizontal, NavIcon icon) {
    const bool pressed = ImGui::InvisibleButton(label, size, nav_input);
    observe(label);
    const auto id = ImGui::GetItemID();
    const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const float hover = a_.follow(id, Channel::hover, ImGui::IsItemHovered() ? 1.0f : 0.0f, 0.13f, 0.0f);
    const float on = a_.follow(id, Channel::selection, selected ? 1.0f : 0.0f, 0.18f, selected ? 1.0f : 0.0f);
    auto& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(min, max, t_.ink(with_alpha(t_.p.hover, 0.36f * hover + (horizontal ? 0.28f : 0.58f) * on)),
                       t_.px(t_.m.field_radius));
    if (!horizontal && on > 0.002f) {
        const ImVec2 from{min.x, min.y + t_.px(t_.m.inline_gap)};
        draw.AddRectFilled(from, {min.x + t_.px(t_.m.border * 2), max.y - t_.px(t_.m.inline_gap)},
                           t_.ink(with_alpha(t_.accent, on)), t_.px(t_.m.border));
    }
    focus_ring(t_, draw, min, max);

    const Rgba glyph = mix(t_.p.secondary, t_.p.text, std::max(on, hover * 0.65f));
    const float inset = t_.px(t_.m.nav_pad);
    float left = min.x + inset;
    if (icon == NavIcon::grid) {
        draw_grid(t_, draw, {left + t_.px(t_.m.nav_icon * 0.6f), (min.y + max.y) * 0.5f + t_.px(1)},
                  mix(glyph, t_.focus(), on));
        left += t_.px(t_.m.nav_icon + t_.m.inline_gap);
    }
    ellipsis(draw, {left, (min.y + max.y - ImGui::GetTextLineHeight()) * 0.5f},
             {max.x - inset, max.y}, glyph, label);
    if (ImGui::CalcTextSize(label, nullptr, true).x > max.x - inset - left) tooltip(label);
    return pressed;
}

void Widgets::nav_indicator(ImVec2 min, ImVec2 max) {
    const auto id = ImGui::GetID("##navigation-indicator");
    const float origin = ImGui::GetWindowPos().x - ImGui::GetScrollX();
    const float pad = t_.px(t_.m.inline_gap);
    const float left = min.x + pad - origin, right = max.x - pad - origin;
    const float x0 = origin + a_.follow(id, Channel::indicator_left, left, 0.17f, left);
    const float x1 = origin + a_.follow(id, Channel::indicator_right, right, 0.17f, right);
    const float y = max.y - t_.px(t_.m.border * 2);
    ImGui::GetWindowDrawList()->AddRectFilled({x0, y}, {x1, max.y}, t_.ink(t_.accent), t_.px(t_.m.border));
}

bool Widgets::checkbox(const char* label, bool& value, float width, bool disabled) {
    const float height = t_.px(t_.m.row);
    if (width <= 0) width = ImGui::GetContentRegionAvail().x;
    ImGui::BeginDisabled(disabled);
    const bool clicked = ImGui::InvisibleButton(label, {std::max(1.0f, width), height}, nav_input);
    if (clicked) {
        value = !value;
        ImGui::MarkItemEdited(ImGui::GetItemID());
    }
    observe(label);
    const auto id = ImGui::GetItemID();
    const float hover = a_.follow(id, Channel::hover, ImGui::IsItemHovered() ? 1.0f : 0.0f, 0.13f, 0.0f);
    const float on = a_.follow(id, Channel::selection, value ? 1.0f : 0.0f, 0.16f, value ? 1.0f : 0.0f);
    const auto row = ImGui::GetItemRectMin();
    const float edge = t_.px(t_.m.checkbox);
    const ImVec2 min{row.x, std::floor(row.y + (height - edge) * 0.5f)};
    const ImVec2 max = min + ImVec2(edge, edge);
    auto& draw = *ImGui::GetWindowDrawList();
    const Rgba on_fill = t_.accent_on(t_.p.field, 1.0f);
    const Rgba fill = mix(mix(t_.p.field, t_.p.hover, hover), on_fill, on);
    draw.AddRectFilled(min, max, t_.ink(fill), t_.px(t_.m.small_radius));
    draw.AddRect(min, max, t_.ink(mix(t_.p.border, t_.focus(), std::max(hover * 0.48f, on * 0.4f))),
                 t_.px(t_.m.small_radius), t_.px(t_.m.border));
    if (on > 0.001f) {
        const ImVec2 start = min + ImVec2(edge * 0.23f, edge * 0.51f);
        const ImVec2 elbow = min + ImVec2(edge * 0.43f, edge * 0.70f);
        const ImVec2 end = min + ImVec2(edge * 0.77f, edge * 0.31f);
        const float first = std::min(1.0f, on * 2.5f);
        const float second = std::max(0.0f, (on - 0.4f) / 0.6f);
        const float lightness = fill.r * 0.2126f + fill.g * 0.7152f + fill.b * 0.0722f;
        const auto check = t_.ink(with_alpha(lightness > 0.55f ? t_.p.black : t_.p.text, on));
        draw.AddLine(start, start + (elbow - start) * first, check, t_.px(1.6f));
        if (second > 0) draw.AddLine(elbow, elbow + (end - elbow) * second, check, t_.px(1.6f));
    }
    text_at(t_, draw, {max.x + t_.px(9), row.y + (height - ImGui::GetTextLineHeight()) * 0.5f},
            disabled ? t_.p.disabled : t_.p.text, label);
    focus_ring(t_, draw, row - ImVec2(t_.px(3), 0), ImGui::GetItemRectMax());
    ImGui::EndDisabled();
    return clicked;
}

bool Widgets::slider(const char* label, float& value, float min, float max, const char* format) {
    double next = value;
    if (!scalar(label, next, min, max, false, format)) return false;
    value = static_cast<float>(next);
    return true;
}

bool Widgets::slider(const char* label, int& value, int min, int max, const char* format) {
    double next = value;
    if (!scalar(label, next, min, max, true, format)) return false;
    value = static_cast<int>(next);
    return true;
}

bool Widgets::scalar(const char* label, double& value, double minimum, double maximum, bool integral, const char* format) {
    const ImVec2 top = ImGui::GetCursorScreenPos();
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    const float line_height = ImGui::GetTextLineHeight();
    ImGui::Dummy({width, line_height + t_.px(t_.m.label_gap) - ImGui::GetStyle().ItemSpacing.y});
    const ImVec2 frame = ImGui::GetCursorScreenPos();
    const float grab = t_.px(t_.m.thumb);
    const auto rail = slider_rail(frame.x, frame.x + width, grab);
    const bool valid = std::isfinite(minimum) && std::isfinite(maximum) && minimum < maximum;
    const double native_min = valid ? minimum : 0.0, native_max = valid ? maximum : 1.0;
    double adjusted = valid && std::isfinite(value) ? std::clamp(value, minimum, maximum) : native_min;
    ImGui::PushID(label);
    const auto id = ImGui::GetID("##value");
    const bool terminal_mouse_sample = valid && ImGui::GetActiveID() == id &&
        GImGui->ActiveIdSource == ImGuiInputSource_Mouse && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
        ImGui::IsMousePosValid();
    const float pointer = ImGui::GetIO().MousePos.x - GImGui->SliderGrabClickOffset;
    ImGui::BeginDisabled(!valid);
    ImGui::SetNextItemWidth(width);
    const ImVec4 invisible{};
    ImGui::PushStyleColor(ImGuiCol_FrameBg, invisible);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, invisible);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, invisible);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, invisible);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, invisible);
    ImGui::PushStyleColor(ImGuiCol_Text, invisible);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, invisible);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, std::max(0.0f, (t_.px(t_.m.slider) - line_height) * 0.5f)});
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, grab);
    // Use the same floating-point behavior for both types. Discrete values still use
    // integer navigation steps and round on commitment, independent of the display format.
    constexpr auto flags = ImGuiSliderFlags_NoInput | ImGuiSliderFlags_NoRoundToFormat;
    bool commit = ImGui::SliderScalar("##value", ImGuiDataType_Double, &adjusted, &native_min, &native_max,
                                     integral ? "%.0f" : "%.6f", flags);
    if (terminal_mouse_sample) {
        adjusted = std::lerp(minimum, maximum, rail.fraction_at(pointer));
        commit = true;
    }
    if (integral) adjusted = std::round(adjusted);
    const bool edited = valid && commit && value != adjusted;
    if (edited) {
        value = adjusted;
        if (terminal_mouse_sample) ImGui::MarkItemEdited(id);
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(7);
    ImGui::EndDisabled();
    ImGui::PopID();
    observe(label);

    const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const float normalized = static_cast<float>(slider_fraction(value, minimum, maximum));
    const float duration = ImGui::IsItemActive() || terminal_mouse_sample ? 0.0f : 0.10f;
    const float location = a_.follow(id, Channel::fill, normalized, duration, normalized);
    const float hover = a_.follow(id, Channel::hover, (ImGui::IsItemHovered() || ImGui::IsItemActive()) ? 1.0f : 0.0f,
                                  0.13f, 0.0f);
    const float x0 = rail.first, x1 = rail.last;
    const float thumb = rail.at(location);
    const float center = (min.y + max.y) * 0.5f;
    const float half_line = t_.px(t_.m.track * 0.5f);
    auto& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled({x0, center - half_line}, {x1, center + half_line},
                       t_.ink(mix(t_.p.track, t_.p.border, hover * 0.35f)), half_line);
    if (thumb > x0 + 0.25f) {
        draw.AddRectFilled({x0, center - half_line}, {thumb, center + half_line},
                           t_.ink(mix(t_.accent, t_.p.text, hover * 0.14f)), half_line);
    }
    const float thumb_height = t_.px(t_.m.thumb_height * 0.5f + hover);
    const auto thumb_min = ImVec2(thumb - grab * 0.5f, center - thumb_height);
    const auto thumb_max = ImVec2(thumb + grab * 0.5f, center + thumb_height);
    draw.AddRectFilled(thumb_min + ImVec2(0, t_.px(1)), thumb_max + ImVec2(0, t_.px(1)),
                       t_.ink(with_alpha(t_.p.black, 0.55f)), t_.px(3));
    draw.AddRectFilled(thumb_min, thumb_max, t_.ink(t_.p.text), t_.px(3));
    focus_ring(t_, draw, min - ImVec2(t_.px(2), 0), max + ImVec2(t_.px(2), 0));

    char formatted[64]{};
    if (integral) std::snprintf(formatted, sizeof(formatted), format, static_cast<int>(value));
    else std::snprintf(formatted, sizeof(formatted), format, value);
    t_.push_text(TextRole::value);
    const float value_width = ImGui::CalcTextSize(formatted).x;
    const float value_y = top.y + (line_height - ImGui::GetTextLineHeight()) * 0.5f;
    text_at(t_, draw, {top.x + width - value_width, value_y}, mix(t_.p.secondary, t_.focus(), hover), formatted);
    ImGui::PopFont();
    ellipsis(draw, top, {top.x + width - value_width - t_.px(t_.m.inline_gap), top.y + line_height + 1},
             valid ? t_.p.text : t_.p.disabled, label);
    return edited;
}

bool Widgets::combo(const char* label, int& value, std::span<const char* const> options) {
    ImGui::TextUnformatted(label);
    ImGui::PushID(label);
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    ImGui::BeginDisabled(options.empty());
    const bool pressed = ImGui::InvisibleButton("##field", {width, t_.px(t_.m.field)}, nav_input);
    ImGui::EndDisabled();
    observe(label);
    if (pressed) ImGui::OpenPopup("##options");
    const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const auto id = ImGui::GetItemID();
    const bool opened = anchored_popup("##options", ImGui::IsItemVisible() && !options.empty());
    const float hover = a_.follow(id, Channel::hover, ImGui::IsItemHovered() ? 1.0f : 0.0f, 0.13f, 0.0f);
    const float reveal = a_.follow(id, Channel::popup, opened ? 1.0f : 0.0f, 0.20f, 0.0f);
    const float row = t_.px(t_.m.popup_row);
    auto& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(min, max, t_.ink(mix(t_.p.field, t_.p.hover, std::max(hover, reveal * 0.6f))),
                       t_.px(t_.m.field_radius));
    draw.AddRect(min, max, t_.ink(t_.accent_on(t_.p.border, 0.46f * reveal)),
                 t_.px(t_.m.field_radius), t_.px(t_.m.border));
    focus_ring(t_, draw, min, max);
    const bool valid = value >= 0 && static_cast<std::size_t>(value) < options.size();
    ellipsis(draw, {min.x + t_.px(t_.m.popup_pad), (min.y + max.y - ImGui::GetTextLineHeight()) * 0.5f},
             max - ImVec2(t_.px(27), 0), options.empty() ? t_.p.disabled : t_.p.text,
             valid ? options[static_cast<std::size_t>(value)] : options.empty() ? "No options" : "Select");
    const float angle = std::numbers::pi_v<float> * reveal;
    const auto rotate = [angle](ImVec2 p) {
        return ImVec2(p.x * std::cos(angle) - p.y * std::sin(angle),
                      p.x * std::sin(angle) + p.y * std::cos(angle));
    };
    const ImVec2 center{max.x - t_.px(15), (min.y + max.y) * 0.5f};
    const ImVec2 arrow[] = {center + rotate({-t_.px(4), -t_.px(2)}), center + rotate({0, t_.px(2)}),
                            center + rotate({t_.px(4), -t_.px(2)})};
    draw.AddPolyline(arrow, 3, t_.ink(t_.p.secondary), t_.px(1.6f));

    bool changed = false;
    if (opened) {
        const auto place = place_popup(t_, min, max, width, row * static_cast<float>(std::min<std::size_t>(8, options.size()))
                                       + t_.px(t_.m.popup_pad * 1.2f), false);
        ImGui::SetNextWindowPos(place.pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize({place.width, place.height});
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * std::lerp(0.45f, 1.0f, reveal));
        const float pad = t_.px(t_.m.popup_pad * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {pad, pad});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
        const ImVec4 invisible{};
        ImGui::PushStyleColor(ImGuiCol_Header, invisible);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, invisible);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, invisible);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, invisible);
        if (ImGui::BeginPopup("##options", ImGuiWindowFlags_NoSavedSettings)) {
            for (std::size_t index = 0; index < options.size(); ++index) {
                const bool selected = value == static_cast<int>(index);
                ImGui::PushID(static_cast<int>(index));
                if (ImGui::Selectable("##option", selected, 0, {0, row})) {
                    changed = value != static_cast<int>(index);
                    value = static_cast<int>(index);
                }
                observe(options[index]);
                if (selected) ImGui::SetItemDefaultFocus();
                if (ImGui::IsItemVisible()) {
                    const auto first = ImGui::GetItemRectMin(), last = ImGui::GetItemRectMax();
                    const float hover_amount = a_.follow(ImGui::GetItemID(), Channel::hover,
                        ImGui::IsItemHovered() ? 1.0f : 0.0f, 0.12f, 0.0f);
                    auto& list = *ImGui::GetWindowDrawList();
                    const ImVec2 inset{0, t_.px(1)};
                    if (selected || hover_amount > 0.002f) {
                        const auto fill = selected ? t_.accent_on(t_.p.field, 0.17f + hover_amount * 0.10f)
                                                   : mix(t_.p.popup, t_.p.hover, hover_amount);
                        list.AddRectFilled(first + inset, last - inset, t_.ink(fill), t_.px(t_.m.small_radius));
                    }
                    focus_ring(t_, list, first + inset, last - inset);
                    ellipsis(list, {first.x + pad, first.y + (row - ImGui::GetTextLineHeight()) * 0.5f},
                             last - ImVec2(selected ? t_.px(22) : pad, 0), t_.p.text, options[index]);
                    if (selected) {
                        const ImVec2 mark_center = {last.x - t_.px(11), first.y + row * 0.5f};
                        const ImVec2 mark[] = {mark_center + ImVec2(-t_.px(4), 0),
                                               mark_center + ImVec2(-t_.px(1), t_.px(3)),
                                               mark_center + ImVec2(t_.px(4), -t_.px(3))};
                        list.AddPolyline(mark, 3, t_.ink(t_.focus()), t_.px(1.6f));
                    }
                }
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(3);
    }
    ImGui::PopID();
    return changed;
}

bool Widgets::button(const char* label, ButtonVariant variant, bool disabled) {
    const bool primary = variant == ButtonVariant::primary;
    const float padding = t_.px(t_.m.popup_pad);
    const ImVec2 size{ImGui::CalcTextSize(label, nullptr, true).x + padding * 2, t_.px(t_.m.field)};
    ImGui::BeginDisabled(disabled);
    const bool pressed = ImGui::InvisibleButton(label, size, nav_input);
    observe(label);
    const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const auto id = ImGui::GetItemID();
    const float hover = a_.follow(id, Channel::hover, ImGui::IsItemHovered() ? 1.0f : 0.0f, 0.13f, 0.0f);
    const float down = a_.follow(id, Channel::press, ImGui::IsItemActive() ? 1.0f : 0.0f, 0.10f, 0.0f);
    const Rgba base = mix(mix(t_.p.field, t_.p.hover, hover), t_.p.pressed, down);
    const Rgba fill = primary ? t_.accent_on(base, 0.25f + hover * 0.09f + down * 0.12f) : base;
    auto& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(min, max, t_.ink(fill), t_.px(t_.m.field_radius));
    draw.AddRect(min, max, t_.ink(t_.accent_on(t_.p.border, primary ? 0.47f + hover * 0.14f : 0.0f)),
                 t_.px(t_.m.field_radius), t_.px(t_.m.border));
    text_at(t_, draw, {min.x + padding, (min.y + max.y - ImGui::GetTextLineHeight()) * 0.5f},
            disabled ? t_.p.disabled : t_.p.text, label);
    focus_ring(t_, draw, min, max);
    ImGui::EndDisabled();
    return pressed;
}

void Widgets::swatch(ImVec2 min, ImVec2 max, Rgba color, float hover) const {
    auto& draw = *ImGui::GetWindowDrawList();
    const ImVec2 center = (min + max) * 0.5f;
    const float rounding = t_.px(t_.m.small_radius);
    const auto light = t_.ink(t_.p.border);
    draw.AddRectFilled(min, max, t_.ink(t_.p.track), rounding);
    draw.AddRectFilled(min, center, light, rounding, ImDrawFlags_RoundCornersTopLeft);
    draw.AddRectFilled(center, max, light, rounding, ImDrawFlags_RoundCornersBottomRight);
    draw.AddRectFilled(min, max, t_.ink(color), rounding);
    draw.AddRect(min, max, t_.ink(mix(t_.p.secondary, t_.focus(), hover)),
                 rounding, t_.px(t_.m.border + 0.45f * hover));
}

void Widgets::color(const char* label, ColorSetting& value, const HueClock& clock, ColorEditor& editor, bool individual) {
    const float size = t_.px(t_.m.swatch);
    ImGui::PushID(label);
    const bool pressed = ImGui::InvisibleButton("##swatch", {size, size}, nav_input);
    observe(label);
    if (pressed && !ImGui::IsPopupOpen("##picker")) {
        read_rgb(editor, value.base);
        editor.previous = value.base;
        editor.previous_hsv = editor.hsv;
        editor.hex_active = false;
        editor.status = nullptr;
        ImGui::OpenPopup("##picker");
    }
    const auto id = ImGui::GetItemID();
    const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
    const float hover = a_.follow(id, Channel::hover, ImGui::IsItemHovered() ? 1.0f : 0.0f, 0.13f, 0.0f);
    const bool open = anchored_popup("##picker", ImGui::IsItemVisible());
    const float reveal = a_.follow(id, Channel::popup, open ? 1.0f : 0.0f, 0.21f, 0.0f);
    swatch(min, max, clock.color(value), std::max(hover, reveal));
    focus_ring(t_, *ImGui::GetWindowDrawList(), min - ImVec2(2, 2), max + ImVec2(2, 2));
    if (!open) {
        tooltip(label);
        ImGui::PopID();
        return;
    }

    const auto place = place_popup(t_, min, max, t_.px(t_.m.picker_width),
                                   t_.px(value.animated ? t_.m.picker_animated_height : t_.m.picker_height), true);
    ImGui::SetNextWindowPos(place.pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize({place.width, 0});
    ImGui::SetNextWindowSizeConstraints({place.width, 0}, {place.width, place.height});
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * std::lerp(0.53f, 1.0f, reveal));
    if (ImGui::BeginPopup("##picker", ImGuiWindowFlags_NoSavedSettings)) {
        t_.push_text(TextRole::section);
        ImGui::TextUnformatted(label);
        ImGui::PopFont();
        auto channels = editor.hsv;
        ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x));
        constexpr ImGuiColorEditFlags picker_flags = ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoSidePreview |
            ImGuiColorEditFlags_NoOptions | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_PickerHueBar |
            ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_InputHSV;
        if (ImGui::ColorPicker4("##picker_color", channels.data(), picker_flags)) {
            write_hsv(editor, value, channels);
        }
        observe("Color field");

        const float swatches_x = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x
            - size * 2 - t_.px(t_.m.popup_gap);
        const char* modes[] = {"HEX", "RGB", "HSV"};
        for (int mode = 0; mode < 3; ++mode) {
            if (mode != 0) ImGui::SameLine(0, t_.px(t_.m.popup_gap));
            if (button(modes[mode], editor.channel_mode == mode ? ButtonVariant::primary : ButtonVariant::secondary)) {
                editor.channel_mode = mode;
                editor.hex_active = false;
            }
        }
        ImGui::SameLine(swatches_x);
        auto current_pos = ImGui::GetCursorScreenPos();
        current_pos.y += (t_.px(t_.m.field) - size) * 0.5f;
        ImGui::SetCursorScreenPos(current_pos);
        if (ImGui::InvisibleButton("##current", {size, size}, nav_input)) {
            ImGui::SetClipboardText(hex_rgba(value.base).c_str());
            editor.status = "Copied";
        }
        observe("Copy current color");
        swatch(current_pos, current_pos + ImVec2(size, size), clock.color(value), ImGui::IsItemHovered() ? 1.0f : 0.0f);
        tooltip(value.animated ? "Copy configured color as RRGGBBAA" : "Copy current color as RRGGBBAA");
        ImGui::SameLine(0, t_.px(t_.m.popup_gap));
        const auto previous_pos = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##previous", {size, size}, nav_input)) {
            value.base = editor.previous;
            editor.hsv = editor.previous_hsv;
        }
        observe("Restore previous color");
        swatch(previous_pos, previous_pos + ImVec2(size, size), editor.previous, ImGui::IsItemHovered() ? 1.0f : 0.0f);
        tooltip("Restore previous color");

        ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x));
        if (editor.channel_mode == 0) {
            if (!editor.hex_active) {
                std::snprintf(editor.hex.data(), editor.hex.size(), "%s", hex_rgba(value.base).c_str());
                editor.hex_original = value.base;
                editor.hex_original_hsv = editor.hsv;
            }
            reject_invalid_hex_shortcut(editor);
            if (ImGui::InputText("##hex", editor.hex.data(), editor.hex.size(), ImGuiInputTextFlags_AutoSelectAll)) {
                if (const auto parsed = parse_hex(editor.hex.data())) {
                    value.base = *parsed;
                    read_rgb(editor, value.base);
                    editor.status = nullptr;
                } else {
                    value.base = editor.hex_original;
                    editor.hsv = editor.hex_original_hsv;
                }
            }
            editor.hex_active = ImGui::IsItemActive();
            observe("Hexadecimal color");
            tooltip("RRGGBB or RRGGBBAA");
        } else {
            constexpr ImGuiColorEditFlags edit_flags = ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoOptions |
                ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_Float;
            if (editor.channel_mode == 1) {
                float numeric[4]{value.base.r, value.base.g, value.base.b, value.base.a};
                if (ImGui::ColorEdit4("##channels", numeric,
                        edit_flags | ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_InputRGB)) {
                    value.base = {bounded_channel(numeric[0], value.base.r), bounded_channel(numeric[1], value.base.g),
                                  bounded_channel(numeric[2], value.base.b), bounded_channel(numeric[3], value.base.a)};
                    read_rgb(editor, value.base);
                }
            } else {
                auto numeric = editor.hsv;
                if (ImGui::ColorEdit4("##channels", numeric.data(),
                        edit_flags | ImGuiColorEditFlags_DisplayHSV | ImGuiColorEditFlags_InputHSV)) {
                    write_hsv(editor, value, numeric);
                }
            }
            observe("Numeric color channels");
        }

        if (button("Copy")) {
            ImGui::SetClipboardText(hex_rgba(value.base).c_str());
            editor.status = "Copied";
        }
        ImGui::SameLine();
        if (button("Paste")) {
            if (const auto parsed = clipboard_color()) {
                value.base = *parsed;
                read_rgb(editor, value.base);
                editor.hex_active = false;
                editor.status = "Pasted";
            } else {
                editor.status = "Invalid HEX";
            }
        }
        if (editor.status) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(vector(t_.p.secondary), "%s", editor.status);
        }

        if (individual || value.animated) separator();
        if (individual) checkbox("Animate this color", value.animated);
        if (value.animated) {
            if (individual) slider("RGB speed", value.rate, 0.05f, 1.0f, "%.2f Hz");
            slider("Saturation", value.saturation, 0.0f, 1.0f, "%.2f");
            slider("Brightness", value.brightness, 0.0f, 1.0f, "%.2f");
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
}

void Widgets::separator() const {
    const auto at = ImGui::GetCursorScreenPos();
    const float width = std::max(0.0f, ImGui::GetContentRegionAvail().x);
    const float y = std::floor(at.y + t_.px(t_.m.section_gap * 0.33f)) + 0.5f;
    ImGui::GetWindowDrawList()->AddLine({at.x, y}, {at.x + width, y}, t_.ink(t_.p.line), t_.px(t_.m.border));
    ImGui::Dummy({width, t_.px(t_.m.section_gap * 0.7f)});
}

void Widgets::tooltip(const char* text) {
    const auto id = ImGui::GetItemID();
    if (id == 0) return;
    const bool ready = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_DelayNormal);
    const float fade = a_.follow(id, Channel::tooltip, ready ? 1.0f : 0.0f, 0.14f, 0.0f);
    if (!ready || fade < 0.002f) return;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * fade);
    if (ImGui::BeginTooltip()) {
        t_.push_text(TextRole::tooltip);
        ImGui::TextUnformatted(text, ImGui::FindRenderedTextEnd(text));
        ImGui::PopFont();
        ImGui::EndTooltip();
    }
    ImGui::PopStyleVar();
}

} // namespace nfs::gui
