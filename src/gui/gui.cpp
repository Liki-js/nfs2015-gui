#define IMGUI_DEFINE_MATH_OPERATORS
#include "gui.hpp"

#include "geometry.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <span>
#include <stdexcept>
#include <utility>

namespace nfs::gui {
namespace {

constexpr char panel_window[] = "##NFS_GUI";

} // namespace

Gui::Gui(const Settings& settings) {
    if (!commit_settings(settings)) throw std::invalid_argument("Invalid initial GUI settings");
}

bool Gui::commit_settings(const Settings& settings) {
    if (!valid_settings(settings)) return false;
    settings_ = settings;
    return true;
}

bool Gui::apply_settings(const Settings& settings) {
    if (settings == settings_) return true;
    if (!commit_settings(settings)) return false;
    cancel_input();
    return true;
}

void Gui::init(const std::filesystem::path& fonts, Log& log) {
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Keep press/release events ordered when a fast native message burst reaches one frame.
    io.ConfigInputTrickleEventQueue = true;
    theme_.init(fonts, log);
    content_scrollbar_ = 0;
    scroll_restore_layouts_ = content_scroll_units_ > 0.0f ? 2u : 0u;
}

void Gui::configure(ImVec2 display_size, float dpi_scale) {
    adaptive_layout_ = false;
    configure_layout(display_size, effective_scale(dpi_scale, settings_.scale, display_size.x, display_size.y));
}

void Gui::configure_adaptive(Extent layout) {
    adaptive_layout_ = true;
    configure_layout({layout.width, layout.height}, adaptive_scale(layout, settings_.scale));
}

void Gui::configure_layout(ImVec2 display_size, float scale) {
    if (display_size != display_size_ || scale != layout_scale_) {
        scroll_restore_layouts_ = content_scroll_units_ > 0.0f ? 2u : 0u;
    }
    display_size_ = display_size;
    layout_scale_ = scale;
    if (scale > 0.0f) theme_.update(scale);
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

    if (cancel_pending_) {
        cancel_pending_ = false;
        general_.cancel_input();
        ImGui::ClearActiveID();
        if (!GImGui->OpenPopupStack.empty()) ImGui::ClosePopupToLevel(0, false);
        GImGui->WantTextInputNextFrame = -1;
    }
    ImGui::NewFrame();
    // ImGui ends the move on release. Keep that frame's pointer position too.
    const auto& io = ImGui::GetIO();
    if (drag_ && (io.MouseDown[ImGuiMouseButton_Left] || ImGui::IsMouseReleased(ImGuiMouseButton_Left)) &&
        ImGui::IsMousePosValid(&io.MousePos)) {
        drag_->offset = io.MousePos - drag_->pointer;
    }
    const float step = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, 0.1f) : 0.0f;
    animations_.begin(step, settings_.animation_speed, reduced_motion);
    visibility_.advance(visible_ ? 1.0f : 0.0f, animations_.seconds(),
                        reduced_motion ? 0.0f : (visible_ ? 0.24f : 0.19f),
                        visible_ ? Easing::out : Easing::in_out);
    accent_clock_.advance(step, settings_.accent.rate);
    general_.advance(step);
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
    recenter_pending_ = false;
    drag_.reset();
}

void Gui::center(InputValidity input) {
    set_panel_position(0.5f, 0.5f, input, true);
}

void Gui::set_panel_position(float x, float y, InputValidity input, bool recenter) {
    if (!recenter && settings_.position_x == x && settings_.position_y == y) return;
    auto edited = settings_;
    edited.position_x = x;
    edited.position_y = y;
    static_cast<void>(input.commit([&]() noexcept {
        if (commit_settings(edited) && recenter) recenter_pending_ = true;
    }));
}

bool Gui::needs_blur() const {
    return layout_scale_ > 0.0f && visibility_.value() > 0.002f && settings_.blur > 0.0f && settings_.opacity < 100.0f;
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

void Gui::draw_chrome(ImVec2 min, ImVec2 max, BlurImage blur, bool effects) const {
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
    if (blur.texture != ImTextureID_Invalid) {
        const float crossfade = std::clamp(settings_.blur / 17.0f, 0.0f, 1.0f);
        draw.AddImageRounded(blur.texture, min, max, blur.uv_min, blur.uv_max, t.ink({1, 1, 1, crossfade}), radius);
    }

    const float material = settings_.opacity * 0.01f;
    const auto pixel_scale = ImGui::GetIO().DisplayFramebufferScale;
    const float panel_pixels = (max.x - min.x) * (max.y - min.y) * pixel_scale.x * pixel_scale.y;
    if (adaptive_layout_ && panel_pixels >= 2'000'000.0f) {
        // Compose the two material tints once per pixel. Each scissor owns a
        // disjoint region of the same rounded outer shape.
        const float base_alpha = material * ImGui::GetStyle().Alpha;
        const auto paint_material = [&](Rgba tint, float opacity, ImVec2 first, ImVec2 last) {
            const float top_alpha = base_alpha * opacity;
            const float alpha = top_alpha + base_alpha * (1.0f - top_alpha);
            if (alpha <= 0.0f) return;
            auto fill = mix(t.p.panel, tint, top_alpha / alpha);
            fill.a = alpha;
            draw.PushClipRect(first, last, true);
            draw.AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(vector(fill)), radius);
            draw.PopClipRect();
        };
        const ImVec2 junction{std::floor(min.x + sidebar + 0.5f), std::floor(min.y + header + 0.5f)};
        const ImVec2 outer_min{min.x - 1.0f, min.y - 1.0f}, outer_max{max.x + 1.0f, max.y + 1.0f};
        paint_material(t.p.header, 0.77f, outer_min, {outer_max.x, junction.y});
        paint_material(t.p.sidebar, 0.64f, {outer_min.x, junction.y}, {junction.x, outer_max.y});
        paint_material(t.p.content, 0.35f, junction, outer_max);
    } else {
        draw.AddRectFilled(min, max, t.ink(with_alpha(t.p.panel, material)), radius);
        draw.AddRectFilled(min, {max.x, min.y + header}, t.ink(with_alpha(t.p.header, material * 0.77f)), radius,
                           ImDrawFlags_RoundCornersTop);
        draw.AddRectFilled({min.x, min.y + header}, {min.x + sidebar, max.y},
                           t.ink(with_alpha(t.p.sidebar, material * 0.64f)), radius, ImDrawFlags_RoundCornersBottomLeft);
        draw.AddRectFilled({min.x + sidebar, min.y + header}, max,
                           t.ink(with_alpha(t.p.content, material * 0.35f)), radius, ImDrawFlags_RoundCornersBottomRight);
    }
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

void Gui::draw(ImTextureID blurred_scene, bool effects, InputValidity input) {
    const auto panel = prepare_panel(input);
    BlurImage blur;
    if (blurred_scene != ImTextureID_Invalid && panel.size.x > 0) {
        const auto min = panel.position;
        const auto max = min + panel.size;
        blur = {blurred_scene, {min.x / display_size_.x, min.y / display_size_.y},
                              {max.x / display_size_.x, max.y / display_size_.y}};
    }
    draw_prepared(panel, blur, effects, input);
}

PanelGeometry Gui::prepare_panel(InputValidity input) {
    const auto& t = theme_;
    const float fade = visibility_.value();
    panel_ = {};
    if (layout_scale_ == 0.0f || fade < 0.002f) return {};
    const float margin = t.px(t.m.margin);
    const ImVec2 room(std::max(1.0f, display_size_.x - margin * 2.0f),
                      std::max(1.0f, display_size_.y - margin * 2.0f));
    const ImVec2 size(std::min(room.x, t.px(t.m.width)), std::min(room.y, t.px(t.m.height)));
    const ImVec2 travel = room - size;
    if (drag_) {
        const float x = travel.x > 0.0f
            ? std::clamp(drag_->origin.x + drag_->offset.x / travel.x, 0.0f, 1.0f) : settings_.position_x;
        const float y = travel.y > 0.0f
            ? std::clamp(drag_->origin.y + drag_->offset.y / travel.y, 0.0f, 1.0f) : settings_.position_y;
        set_panel_position(x, y, input);
    }
    const ImVec2 fixed{
        std::floor(margin + settings_.position_x * travel.x),
        std::floor(margin + settings_.position_y * travel.y)};
    const ImVec2 pos{fixed.x, fixed.y + std::min(t.px(5) * (1.0f - fade), display_size_.y - margin - fixed.y - size.y)};
    panel_ = {pos.x, pos.y, pos.x + size.x, pos.y + size.y};
    return {pos, size};
}

void Gui::draw_prepared(PanelGeometry panel, BlurImage blur, bool effects, InputValidity input) {
    const auto& t = theme_;
    if (layout_scale_ == 0.0f) return;
    if (panel.size.x <= 0.0f) {
        t.push_text(TextRole::key);
        draw_hotkey({t.px(25), display_size_.y - t.px(44)}, true);
        ImGui::PopFont();
        return;
    }
    const auto [pos, size] = panel;
    const float fade = visibility_.value();
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, fade);
    draw_chrome(pos, pos + size, blur, effects);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
    const bool interactive = visible_ && input.valid();
    if (!interactive) flags |= ImGuiWindowFlags_NoInputs;
    const bool available = ImGui::Begin(panel_window, nullptr, flags);
    ImGui::PopStyleVar();
    if (available) {
        struct Page { const char* label; void (Gui::*draw)(Widgets&, InputValidity); };
        struct Category { const char* label; NavIcon icon; std::span<const Page> pages; };
        static constexpr Page main_pages[] = {{"General", &Gui::draw_general}, {"Statistics", &Gui::draw_frame_rate}};
        const auto main_count = frame_rate_ ? std::size(main_pages) : std::size_t{1};
        const Category categories[] = {{"Main", NavIcon::grid, std::span(main_pages).first(main_count)}};

        Widgets widgets(t, animations_, observer_);
        const float header = t.px(t.m.header);
        const float sidebar = t.px(t.m.sidebar);
        const float body_height = std::max(1.0f, size.y - header - t.px(t.m.border * 2));
        ImGui::SetCursorScreenPos(pos + ImVec2(t.px(t.m.header_x), t.px(t.m.header_y)));
        const ImGuiWindowFlags child_flags = ImGuiWindowFlags_NoBackground |
            (interactive ? ImGuiWindowFlags_None : ImGuiWindowFlags_NoInputs);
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
                        static_cast<void>(input.commit([&]() noexcept {
                            category_ = index;
                            page_ = 0;
                        }));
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
        if (ImGui::InvisibleButton("Close menu", {close_size, close_size}, ImGuiButtonFlags_EnableNav)) {
            static_cast<void>(input.commit([&]() noexcept { close_requested_ = true; }));
        }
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
                                index == page_, false) && index != page_) {
                    static_cast<void>(input.commit([&]() noexcept { page_ = index; }));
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
        if (show_body) {
            if (!active_category.pages.empty()) (this->*active_category.pages[page_].draw)(widgets, input);
            const float scroll_y = ImGui::GetScrollY();
            if (scroll_restore_layouts_ != 0) {
                // The first layout measures the content. The next includes the scrollbar.
                ImGui::SetScrollY(std::round(content_scroll_units_ * layout_scale_));
                --scroll_restore_layouts_;
            } else if (const float units = scroll_y / layout_scale_; units != content_scroll_units_ &&
                       !input.commit([&]() noexcept { content_scroll_units_ = units; })) {
                ImGui::SetScrollY(std::round(content_scroll_units_ * layout_scale_));
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void Gui::draw_general(Widgets& widgets, InputValidity input) {
    auto draft = general_;
    const auto edited = draft.draw(widgets, theme_, settings_, accent_clock_);
    const bool settings_changed = edited != settings_;
    static_cast<void>(input.commit([&]() noexcept {
        if (!settings_changed || commit_settings(edited)) general_ = draft;
    }));
}

} // namespace nfs::gui
