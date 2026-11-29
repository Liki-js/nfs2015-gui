#define IMGUI_DEFINE_MATH_OPERATORS
#include "gui/gui.hpp"

#include "gui/geometry.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <span>
#include <utility>

namespace nfs::gui {
namespace {

constexpr char panel_window[] = "##NFS_GUI";

} // namespace

void Gui::init(const std::filesystem::path& fonts, Log& log) {
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Keep press/release events ordered when a fast native message burst reaches one frame.
    io.ConfigInputTrickleEventQueue = true;
    theme_.init(fonts, log);
}

void Gui::configure(ImVec2 display_size, float dpi_scale) {
    display_size_ = display_size;
    theme_.update(effective_scale(dpi_scale, settings_.scale, display_size.x, display_size.y));
}

void Gui::begin_frame(float seconds, bool reduced_motion) {
    const auto* moving = GImGui->MovingWindow;
    const bool moving_panel = moving && moving->RootWindow == ImGui::FindWindowByName(panel_window);
    const bool track_drag = moving_panel && visible_ && !cancel_pending_ && !recenter_pending_;
    if (!track_drag) {
        drag_.reset();
        if (moving_panel) {
            ImGui::StopMouseMovingWindow();
            ImGui::ClearActiveID();
        }
    } else if (!drag_) {
        drag_ = Drag{{settings_.position_x, settings_.position_y}, ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left]};
    }
    recenter_pending_ = false;

    ImGui::NewFrame();
    // ImGui ends the move on release. Keep that frame's pointer position too.
    const auto& io = ImGui::GetIO();
    if (drag_ && (io.MouseDown[ImGuiMouseButton_Left] || ImGui::IsMouseReleased(ImGuiMouseButton_Left)) &&
        ImGui::IsMousePosValid(&io.MousePos)) {
        drag_->offset = io.MousePos - drag_->pointer;
    }
    if (cancel_pending_) {
        cancel_pending_ = false;
        editing_scale_ = false;
        ImGui::ClearActiveID();
        if (!GImGui->OpenPopupStack.empty()) ImGui::ClosePopupToLevel(0, false);
    }
    const float step = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, 0.1f) : 0.0f;
    animations_.begin(step, settings_.animation_speed, reduced_motion);
    visibility_.advance(visible_ ? 1.0f : 0.0f, animations_.seconds(),
                        reduced_motion ? 0.0f : (visible_ ? 0.24f : 0.19f),
                        visible_ ? Easing::out : Easing::in_out);
    accent_clock_.advance(step, settings_.accent.rate);
    preview_clock_.advance(step, preview_.color.rate);
    theme_.accent = accent_clock_.color(settings_.accent);
}

void Gui::toggle() { set_visible(!visible_); }

void Gui::set_visible(bool visible) {
    if (visible_ && !visible) cancel_input();
    visible_ = visible;
}

void Gui::hide_immediately() {
    set_visible(false);
    visibility_ = {};
    panel_ = {};
}

bool Gui::take_close_request() { return std::exchange(close_requested_, false); }

void Gui::cancel_input() {
    cancel_pending_ = true;
    close_requested_ = false;
}

void Gui::center() {
    settings_.position_x = settings_.position_y = 0.5f;
    recenter_pending_ = true;
}

bool Gui::needs_blur() const {
    return visibility_.value() > 0.002f && settings_.blur > 0.0f && settings_.opacity < 100.0f;
}

const char* Gui::hotkey_text(char (&storage)[8]) const {
    if (settings_.menu_key == 0x23) return "End";
    if (settings_.menu_key >= 0x70 && settings_.menu_key <= 0x7a) {
        std::snprintf(storage, sizeof(storage), "F%d", settings_.menu_key - 0x6f);
        return storage;
    }
    return "Insert";
}

void Gui::draw_hotkey(ImVec2 position, bool outline) const {
    auto& draw = *ImGui::GetBackgroundDrawList();
    char key[8]{};
    const auto* label = hotkey_text(key);
    const float gap = theme_.px(theme_.m.inline_gap), height = theme_.px(theme_.m.swatch);
    const float key_width = ImGui::CalcTextSize(label).x + theme_.px(13);
    const char* action = outline ? "Show menu" : "Toggle menu";
    if (outline) {
        draw.AddRectFilled(position - ImVec2(gap, gap),
                           position + ImVec2(key_width + ImGui::CalcTextSize(action).x + gap * 3, height + gap),
                           theme_.ink(with_alpha(theme_.p.panel, 0.94f)), theme_.px(theme_.m.popup_radius));
    }
    draw.AddRectFilled(position, position + ImVec2(key_width, height), theme_.ink(theme_.p.field),
                       theme_.px(theme_.m.small_radius));
    draw.AddRect(position, position + ImVec2(key_width, height), theme_.ink(theme_.p.line), theme_.px(theme_.m.small_radius));
    const float y = position.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
    draw.AddText({position.x + theme_.px(6.5f), y}, theme_.ink(theme_.p.text), label);
    draw.AddText({position.x + key_width + gap, y}, theme_.ink(theme_.p.secondary), action);
}

void Gui::draw_chrome(ImVec2 min, ImVec2 max, ImTextureID blurred_scene, bool effects) const {
    auto& draw = *ImGui::GetBackgroundDrawList();
    const auto& t = theme_;
    const float radius = t.px(t.m.radius);
    const float header = t.px(t.m.header);
    const float sidebar = t.px(t.m.sidebar);
    if (effects) {
        for (int layer = 7; layer > 0; --layer) {
            const float r = t.px(static_cast<float>(layer) * 2.6f + 1.0f);
            const ImVec2 shift{0, std::min(r * 0.38f, t.px(3))};
            const auto shadow = with_alpha(t.p.black, 0.018f + 0.024f * static_cast<float>(7 - layer));
            draw.AddRect(min + shift - ImVec2(r, r), max + shift + ImVec2(r, r),
                         t.ink(shadow), radius + r, t.px(2.8f));
        }
    }
    if (blurred_scene != ImTextureID_Invalid) {
        const float crossfade = std::clamp(settings_.blur / 17.0f, 0.0f, 1.0f);
        const ImVec2 uv0{min.x / display_size_.x, min.y / display_size_.y};
        const ImVec2 uv1{max.x / display_size_.x, max.y / display_size_.y};
        draw.AddImageRounded(blurred_scene, min, max, uv0, uv1, t.ink({1, 1, 1, crossfade}), radius);
    }

    const float material = settings_.opacity * 0.01f;
    draw.AddRectFilled(min, max, t.ink(with_alpha(t.p.panel, material)), radius);
    draw.AddRectFilled(min, {max.x, min.y + header}, t.ink(with_alpha(t.p.header, material * 0.77f)), radius,
                       ImDrawFlags_RoundCornersTop);
    draw.AddRectFilled({min.x, min.y + header}, {min.x + sidebar, max.y},
                       t.ink(with_alpha(t.p.sidebar, material * 0.64f)), radius, ImDrawFlags_RoundCornersBottomLeft);
    draw.AddRectFilled({min.x + sidebar, min.y + header}, max,
                       t.ink(with_alpha(t.p.content, material * 0.35f)), radius, ImDrawFlags_RoundCornersBottomRight);
    const float border = t.px(t.m.border);
    draw.AddLine({min.x + border, min.y + header}, {max.x - border, min.y + header}, t.ink(t.p.line), border);
    draw.AddLine({min.x + sidebar, min.y + header}, {min.x + sidebar, max.y - border}, t.ink(t.p.line), border);
    draw.AddRect(min + ImVec2(border, border) * 0.5f, max - ImVec2(border, border) * 0.5f,
                 t.ink(with_alpha(t.p.border, 0.49f)), std::max(0.0f, radius - border * 0.5f), border);

    const float band_bottom = std::floor(min.y + t.px(t.m.accent_height) + 0.5f);
    if (effects && band_bottom > min.y) {
        const ImVec2 start{min.x + radius, band_bottom}, end{max.x - radius, band_bottom + t.px(t.m.glow_height)};
        const auto hot = t.ink(with_alpha(t.accent, t.glow * 0.29f));
        const auto cool = t.ink(with_alpha(t.accent, 0.0f));
        draw.AddRectFilledMultiColor(start, end, hot, hot, cool, cool);
    }
    draw.PushClipRect(min, {max.x, band_bottom}, true);
    draw.AddRectFilled(min, max, t.ink(t.accent), radius);
    draw.PopClipRect();
}

void Gui::draw(ImTextureID blurred_scene, bool effects) {
    const auto& t = theme_;
    const float fade = visibility_.value();
    panel_ = {};
    if (fade < 0.002f) {
        t.push_text(TextRole::key);
        draw_hotkey({t.px(25), display_size_.y - t.px(44)}, true);
        ImGui::PopFont();
        return;
    }
    const float margin = t.px(t.m.margin);
    const ImVec2 room(std::max(1.0f, display_size_.x - margin * 2.0f),
                      std::max(1.0f, display_size_.y - margin * 2.0f));
    const ImVec2 size(std::min(room.x, t.px(t.m.width)), std::min(room.y, t.px(t.m.height)));
    const ImVec2 travel = room - size;
    if (drag_) {
        if (travel.x > 0.0f) settings_.position_x = std::clamp(drag_->origin.x + drag_->offset.x / travel.x, 0.0f, 1.0f);
        if (travel.y > 0.0f) settings_.position_y = std::clamp(drag_->origin.y + drag_->offset.y / travel.y, 0.0f, 1.0f);
    }
    const ImVec2 fixed{
        std::floor(margin + settings_.position_x * travel.x),
        std::floor(margin + settings_.position_y * travel.y)};
    const ImVec2 pos{fixed.x, fixed.y + std::min(t.px(5) * (1.0f - fade), display_size_.y - margin - fixed.y - size.y)};
    panel_ = {pos.x, pos.y, pos.x + size.x, pos.y + size.y};
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, fade);
    draw_chrome(pos, pos + size, blurred_scene, effects);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (!visible_) flags |= ImGuiWindowFlags_NoInputs;
    const bool available = ImGui::Begin(panel_window, nullptr, flags);
    ImGui::PopStyleVar();
    if (available) {
        struct Page { const char* label; void (Gui::*draw)(Widgets&); };
        struct Category { const char* label; NavIcon icon; std::span<const Page> pages; };
        static constexpr Page main_pages[] = {{"General", &Gui::draw_general}};
        static constexpr Category categories[] = {{"Main", NavIcon::grid, main_pages}};

        Widgets widgets(t, animations_, observer_);
        const float header = t.px(t.m.header);
        const float sidebar = t.px(t.m.sidebar);
        const float body_height = std::max(1.0f, size.y - header - t.px(t.m.border * 2));
        ImGui::SetCursorScreenPos(pos + ImVec2(t.px(t.m.header_x), t.px(t.m.header_y)));
        const ImGuiWindowFlags child_flags = ImGuiWindowFlags_NoBackground |
            (visible_ ? ImGuiWindowFlags_None : ImGuiWindowFlags_NoInputs);
        const float close_size = t.px(t.m.nav_row);
        const bool nav_visible = ImGui::BeginChild("##categories",
            {std::max(1.0f, size.x - close_size - t.px(t.m.header_x * 2 + t.m.gap)), t.px(t.m.nav_row + t.m.gap)},
            ImGuiChildFlags_None, child_flags | ImGuiWindowFlags_HorizontalScrollbar);
        if (nav_visible) {
            t.push_text(TextRole::navigation);
            ImVec2 line_min{}, line_max{};
            for (std::size_t index = 0; index < std::size(categories); ++index) {
                if (index) ImGui::SameLine();
                const auto& category = categories[index];
                const float icon_space = category.icon == NavIcon::none ? 0.0f : t.px(t.m.nav_icon + t.m.inline_gap);
                const float width = std::max(t.px(77),
                    ImGui::CalcTextSize(category.label).x + t.px(t.m.nav_pad * 2) + icon_space);
                if (widgets.nav(category.label, {width, t.px(t.m.nav_row)}, index == category_, true, category.icon)) {
                    if (category_ != index) {
                        category_ = index;
                        page_ = 0;
                    }
                }
                if (index == category_) {
                    line_min = ImGui::GetItemRectMin();
                    line_max = ImGui::GetItemRectMax();
                }
            }
            widgets.nav_indicator(line_min, line_max);
            ImGui::PopFont();
        }
        ImGui::EndChild();

        ImGui::SetCursorScreenPos({pos.x + size.x - t.px(t.m.header_x) - close_size, pos.y + t.px(t.m.header_y)});
        // The close button is available next to a non-modal menu popup.
        ImGui::PushItemFlag(ImGuiItemFlags_NoWindowHoverableCheck, true);
        close_requested_ |= ImGui::InvisibleButton("Close menu", {close_size, close_size}, ImGuiButtonFlags_EnableNav);
        ImGui::PopItemFlag();
        widgets.observe("Close menu");
        const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
        const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        auto& draw = *ImGui::GetWindowDrawList();
        if (hovered || held) draw.AddRectFilled(min, max, t.ink(held ? t.p.pressed : t.p.hover), t.px(t.m.field_radius));
        const auto center = (min + max) * 0.5f;
        const float radius = t.px(4.5f), stroke = t.px(1.5f);
        const auto ink = t.ink(hovered || held ? t.p.text : t.p.secondary);
        draw.AddLine(center - ImVec2(radius, radius), center + ImVec2(radius, radius), ink, stroke);
        draw.AddLine(center - ImVec2(radius, -radius), center + ImVec2(radius, -radius), ink, stroke);
        widgets.tooltip("Close menu");

        ImGui::SetCursorScreenPos(pos + ImVec2(t.px(t.m.nav_pad), header + t.px(t.m.sidebar_top)));
        const bool side_visible = ImGui::BeginChild("##subcategories",
            {sidebar - t.px(t.m.nav_pad * 2), std::max(1.0f, body_height - t.px(t.m.sidebar_footer))},
            ImGuiChildFlags_None, child_flags);
        const auto& active_category = categories[category_];
        if (side_visible) {
            t.push_text(TextRole::navigation);
            for (std::size_t index = 0; index < active_category.pages.size(); ++index) {
                if (widgets.nav(active_category.pages[index].label, {ImGui::GetContentRegionAvail().x, t.px(t.m.nav_row)},
                                index == page_, false)) {
                    page_ = index;
                }
            }
            ImGui::PopFont();
        }
        ImGui::EndChild();
        t.push_text(TextRole::key);
        draw_hotkey({pos.x + t.px(t.m.margin), pos.y + size.y - t.px(t.m.swatch + t.m.margin)}, false);
        ImGui::PopFont();

        ImGui::SetCursorScreenPos(pos + ImVec2(sidebar, header));
        const float gutter = t.px(t.m.scrollbar_inset);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {t.px(t.m.pad), t.px(t.m.content_top)});
        const bool on_scrollbar = content_scrollbar_ != 0 &&
            (GImGui->HoveredIdPreviousFrame == content_scrollbar_ || ImGui::GetActiveID() == content_scrollbar_);
        const auto scroll_id = ImGui::GetID("##scroll-animation");
        const float scroll = animations_.follow(scroll_id, Channel::scroll, on_scrollbar ? 1.0f : 0.0f, 0.15f, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, vector(mix(with_alpha(t.p.border, 0.62f), t.p.secondary, scroll)));
        const bool show_body = ImGui::BeginChild("##content", {std::max(1.0f, size.x - sidebar - gutter), body_height},
            ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened, child_flags);
        auto* content = ImGui::GetCurrentWindow();
        content_scrollbar_ = content->ScrollbarY ? ImGui::GetWindowScrollbarID(content, ImGuiAxis_Y) : 0;
        if (show_body && !active_category.pages.empty()) (this->*active_category.pages[page_].draw)(widgets);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void Gui::draw_general(Widgets& widgets) {
    const auto& t = theme_;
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

    widgets.separator();
    t.push_text(TextRole::section);
    ImGui::TextColored(vector(t.p.secondary), "%s", "Appearance");
    ImGui::PopFont();
    widgets.slider("Background blur", settings_.blur, 0.0f, 100.0f, "%.0f%%");
    widgets.slider("Menu opacity", settings_.opacity, 55.0f, 100.0f, "%.0f%%");
    color_row("Accent color", "Edit accent color", settings_.accent, accent_clock_, accent_editor_, false);
    widgets.checkbox("Animated RGB", settings_.accent.animated);
    if (settings_.accent.animated) widgets.slider("RGB speed", settings_.accent.rate, 0.05f, 1.0f, "%.2f Hz");
    widgets.slider("Animation speed", settings_.animation_speed, 0.25f, 2.0f, "%.2fx");
    // Keep the target geometry fixed while the slider is under the pointer.
    if (!editing_scale_) scale_edit_ = settings_.scale;
    const bool changed = widgets.slider("Interface scale", scale_edit_, 0.85f, 1.5f, "%.2fx");
    const bool active = ImGui::IsItemActive();
    if (!active && (changed || (editing_scale_ && ImGui::IsItemDeactivatedAfterEdit()))) {
        settings_.scale = scale_edit_;
    }
    editing_scale_ = active;
    widgets.tooltip("User multiplier. Windows DPI is applied separately.");
}

} // namespace nfs::gui
