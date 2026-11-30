#include "theme.hpp"

#include "log.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <vector>

namespace nfs::gui {
namespace {

ImFont* load_font(const std::filesystem::path& path) {
    // Read via the filesystem path so the executable can live in a Unicode directory.
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size < 12 || size > 4 * 1024 * 1024) return nullptr;
    std::ifstream font(path, std::ios::binary);
    if (!font) return nullptr;
    std::vector<char> bytes(static_cast<std::size_t>(size));
    if (!font.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return nullptr;
    if (bytes[0] != 0 || bytes[1] != 1 || bytes[2] != 0 || bytes[3] != 0) return nullptr;

    void* owned = ImGui::MemAlloc(bytes.size());
    if (owned == nullptr) return nullptr;
    std::copy(bytes.begin(), bytes.end(), static_cast<char*>(owned));
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(owned, static_cast<int>(size));
}

} // namespace

void Theme::init(const std::filesystem::path& fonts, Log& log) {
    // The current context needs its own style even if the layout scale is unchanged.
    style_applied_ = false;
    ImGuiIO& io = ImGui::GetIO();
    auto* body = load_font(fonts / "Barlow-Medium.ttf");
    headings_ = load_font(fonts / "Barlow-SemiBold.ttf");
    if (!body || !headings_) {
        log.warn("Barlow font asset unavailable; using an embedded fallback for the missing weight");
        if (!body) body = io.Fonts->AddFontDefaultVector();
        if (!headings_) headings_ = body;
    } else {
        log.info("Loaded Barlow Medium and SemiBold");
    }
    io.FontDefault = body;
}

void Theme::update(float scale) {
    if (style_applied_ && scale_ == scale) return;
    ImGuiStyle style{};
    ImGui::StyleColorsDark(&style);
    style.FontSizeBase = m.body_font;
    style.FontScaleDpi = scale;
    style.WindowPadding = {m.popup_pad, m.popup_pad};
    style.FramePadding = {m.inline_gap, m.gap};
    style.ItemSpacing = {m.inline_gap, m.gap};
    style.ItemInnerSpacing = {m.inline_gap, m.gap};
    style.WindowBorderSize = 0;
    style.ChildBorderSize = 0;
    style.PopupBorderSize = m.border;
    style.PopupRounding = m.popup_radius;
    style.FrameRounding = m.field_radius;
    style.GrabRounding = m.small_radius;
    style.ScrollbarSize = m.scrollbar;
    style.ScrollbarRounding = m.small_radius;
    style.WindowMinSize = {1, 1};
    style.HoverDelayNormal = 0.33f;
    style.HoverFlagsForTooltipMouse = ImGuiHoveredFlags_Stationary | ImGuiHoveredFlags_DelayNormal;
    style.DisabledAlpha = 0.55f;
    style.ScaleAllSizes(scale);
    // ImGui truncates scaled sizes, so keep the minimum window and cursor sizes valid.
    style.WindowMinSize.x = std::max(1.0f, style.WindowMinSize.x);
    style.WindowMinSize.y = std::max(1.0f, style.WindowMinSize.y);
    style.MouseCursorScale = std::max(1.0f, style.MouseCursorScale);

    auto* colors = style.Colors;
    colors[ImGuiCol_Text] = vector(p.text);
    colors[ImGuiCol_TextDisabled] = vector(p.disabled);
    colors[ImGuiCol_Border] = vector(p.line);
    colors[ImGuiCol_PopupBg] = vector(p.popup);
    colors[ImGuiCol_FrameBg] = vector(p.field);
    colors[ImGuiCol_FrameBgHovered] = vector(p.hover);
    colors[ImGuiCol_FrameBgActive] = vector(p.pressed);
    colors[ImGuiCol_Header] = vector(p.field);
    colors[ImGuiCol_HeaderHovered] = vector(p.hover);
    colors[ImGuiCol_HeaderActive] = vector(p.pressed);
    colors[ImGuiCol_ScrollbarBg] = vector(with_alpha(p.black, 0.31f));
    colors[ImGuiCol_ScrollbarGrab] = vector(with_alpha(p.border, 0.62f));
    colors[ImGuiCol_ScrollbarGrabHovered] = vector(mix(p.border, p.secondary, 0.30f));
    colors[ImGuiCol_ScrollbarGrabActive] = vector(p.secondary);
    colors[ImGuiCol_NavCursor] = vector(p.secondary);
    ImGui::GetStyle() = style;
    scale_ = scale;
    style_applied_ = true;
}

ImU32 Theme::ink(Rgba color) const { return ImGui::GetColorU32(vector(color)); }

Rgba Theme::focus() const {
    auto color = mix(accent, p.text, 0.49f);
    color.a = 0.88f;
    return color;
}

Rgba Theme::accent_on(Rgba surface, float amount) const {
    auto color = mix(surface, accent, amount * accent.a);
    color.a = surface.a;
    return color;
}

void Theme::push_text(TextRole role) const {
    switch (role) {
        case TextRole::title: ImGui::PushFont(headings_, m.title_font); break;
        case TextRole::section: ImGui::PushFont(headings_, m.section_font); break;
        case TextRole::navigation: ImGui::PushFont(headings_, m.navigation_font); break;
        case TextRole::value: ImGui::PushFont(nullptr, m.value_font); break;
        case TextRole::secondary: ImGui::PushFont(nullptr, m.secondary_font); break;
        case TextRole::tooltip: ImGui::PushFont(nullptr, m.tooltip_font); break;
        case TextRole::key: ImGui::PushFont(headings_, m.key_font); break;
    }
}

ImVec4 vector(Rgba color) { return {color.r, color.g, color.b, color.a}; }

} // namespace nfs::gui
