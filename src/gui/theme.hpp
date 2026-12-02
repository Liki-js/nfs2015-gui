#pragma once

#include "color.hpp"
#include "geometry.hpp"

#include <imgui.h>

#include <filesystem>

namespace nfs { class Log; }

namespace nfs::gui {

struct Metrics {
    float width{panel_width}, height{panel_height}, margin{panel_margin}, radius{12}, border{1};
    float header{50}, header_x{15}, header_y{9}, nav_row{32}, nav_pad{11}, nav_icon{10};
    float sidebar{148}, sidebar_top{14}, sidebar_footer{51};
    float pad{22}, content_top{16}, scrollbar_inset{4}, scrollbar{7};
    float gap{5}, label_gap{4}, section_gap{10}, inline_gap{8};
    float field_radius{6}, row{24}, field{29}, checkbox{15}, swatch{22}, small_radius{4};
    float track{6.5f}, thumb{7}, thumb_height{14}, slider{18};
    float popup_pad{10}, popup_gap{5}, popup_margin{8}, popup_row{27}, popup_radius{9};
    float picker_width{256}, picker_height{360}, picker_animated_height{477};
    float accent_height{2.75f}, glow_height{6};
    float body_font{15}, value_font{13.5f}, secondary_font{13}, navigation_font{14.5f};
    float title_font{21}, section_font{15}, tooltip_font{13}, key_font{12};
};

struct Palette {
    Rgba panel{rgb8(23, 28, 37)};
    Rgba header{rgb8(35, 40, 51)};
    Rgba sidebar{rgb8(15, 20, 29)};
    Rgba content{rgb8(33, 38, 48)};
    Rgba text{rgb8(244, 243, 240)};
    Rgba secondary{rgb8(195, 201, 213)};
    Rgba subdued{rgb8(148, 156, 175)};
    Rgba disabled{rgb8(117, 125, 142)};
    Rgba line{rgb8(69, 76, 90, 160)};
    Rgba border{rgb8(88, 98, 118)};
    Rgba field{rgb8(30, 36, 47)};
    Rgba hover{rgb8(47, 54, 67)};
    Rgba pressed{rgb8(62, 67, 83)};
    Rgba track{rgb8(52, 59, 75)};
    Rgba popup{rgb8(24, 30, 41)};
    Rgba black{rgb8(5, 8, 13)};
    Rgba warning{rgb8(255, 164, 144)};
};

enum class TextRole { title, section, navigation, value, secondary, tooltip, key };

class Theme {
public:
    void init(const std::filesystem::path& fonts, Log& log);
    void update(float scale);
    [[nodiscard]] float px(float units) const { return units * scale_; }
    [[nodiscard]] ImU32 ink(Rgba color) const;
    [[nodiscard]] Rgba focus() const;
    [[nodiscard]] Rgba accent_on(Rgba surface, float amount) const;
    void push_text(TextRole role) const;

    Metrics m;
    Palette p;
    Rgba accent{rgb8(255, 164, 98)};
    float glow{0.48f};

private:
    ImFont* headings_{};
    float scale_{};
    bool style_applied_{};
};

ImVec4 vector(Rgba color);

} // namespace nfs::gui
