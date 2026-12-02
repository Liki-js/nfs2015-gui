#include "gui.hpp"

namespace nfs::gui {

void Gui::draw_frame_rate(Widgets& widgets, InputValidity) {
    theme_.push_text(TextRole::title);
    ImGui::TextUnformatted("Frame rate");
    ImGui::PopFont();
    widgets.separator();
    theme_.push_text(TextRole::title);
    if (const auto* value = std::get_if<features::AvailableFrameRate>(&*frame_rate_)) {
        if (value->fps < 1.0) ImGui::TextUnformatted("<1 FPS");
        else ImGui::Text("%.0f FPS", value->fps);
    } else {
        const char* message = "Could not read frame data";
        switch (std::get<features::FrameRateStatus>(*frame_rate_)) {
        case features::FrameRateStatus::waiting: message = "Waiting for frame data"; break;
        case features::FrameRateStatus::unavailable: message = "Frame data unavailable"; break;
        case features::FrameRateStatus::stale: message = "Frame data is stale"; break;
        case features::FrameRateStatus::error: break;
        }
        ImGui::TextColored(vector(theme_.p.secondary), "%s", message);
    }
    ImGui::PopFont();
}

} // namespace nfs::gui
