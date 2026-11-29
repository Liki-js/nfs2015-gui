#pragma once

#include "gui/gui.hpp"
#include "platform/win32/input.hpp"
#include "renderer.hpp"

namespace nfs::overlay {

struct OverlayOptions {
    bool capture{true};
    bool debug{};
};

class Overlay {
public:
    Overlay(HINSTANCE instance, Target target, Settings settings, Log& log, OverlayOptions options);
    ~Overlay();
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    void initialize(const std::filesystem::path& fonts);
    void run();
    void step(bool present = true);
    [[nodiscard]] const Settings& settings() const { return gui_.settings(); }
    [[nodiscard]] gui::Gui& gui() { return gui_; }
    [[nodiscard]] HWND window() const { return window_; }
    [[nodiscard]] bool open() const { return open_; }
    [[nodiscard]] bool closed() const { return closed_; }
    [[nodiscard]] bool hotkey_registered() const { return registered_; }
    [[nodiscard]] Renderer* renderer() const { return renderer_.get(); }
    [[nodiscard]] unsigned long long submitted_frames() const { return frames_; }

private:
    static LRESULT CALLBACK dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT message(UINT message, WPARAM wparam, LPARAM lparam);
    void set_hotkey(bool enable);
    void hide(bool return_focus);
    void place(const WindowGeometry& geometry);
    void render(HWND target, const WindowGeometry& geometry, bool present);

    HINSTANCE instance_;
    Target target_;
    Log& log_;
    OverlayOptions options_;
    gui::Gui gui_;
    win32::Input input_;
    std::unique_ptr<Renderer> renderer_;
    HWND window_{}, opened_for_{};
    ATOM class_{};
    ImGuiContext* context_{};
    RECT current_bounds_{};
    unsigned long long frames_{}, last_rebuild_{};
    bool platform_ready_{}, registered_{}, hotkey_blocked_{}, hotkey_down_{}, toggle_requested_{};
    bool open_{}, closed_{}, owned_focus_{}, reduced_motion_{};
};

void run_verification_fixture(HINSTANCE instance);
void verify(HINSTANCE instance, const std::filesystem::path& executable,
            const std::filesystem::path& output, bool game, Log& log);

} // namespace nfs::overlay
