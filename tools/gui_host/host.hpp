#pragma once

#include "frame_rate.hpp"
#include "log.hpp"
#include "gui.hpp"
#include "input.hpp"
#include "renderer.hpp"

namespace nfs::host {

struct FrameStatistics {
    unsigned fullscreen_passes{};
    unsigned gui_draws{};
    unsigned frame_copies{};
};

struct VerificationOptions {
    unsigned soak_seconds{};
    bool record{};
    bool fallback{};
};

class FrameRateFixture final : public features::FrameRateSource {
public:
    [[nodiscard]] features::FrameRateSnapshot snapshot() const override;

    features::FrameRateSnapshot data{features::FrameRateStatus::waiting};
    bool fail_on_read{};
};

class Host {
public:
    Host(HINSTANCE instance, Settings settings, RendererOptions options, Log& log,
         const features::FrameRateSource* source);
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    void initialize(const std::filesystem::path& assets, bool verification);
    void run(int show_command);
    void frame(float scene_time, float fixed_seconds = 0, bool effects = true,
               const dx11::FrameDiagnostics* diagnostics = nullptr);
    void set_client_size(unsigned width, unsigned height);
    void recreate_graphics(bool recreate_context = false);
    void toggle_display_mode();
    void set_scene(TestScene scene) { scene_ = scene; }

    [[nodiscard]] HWND window() const { return window_; }
    [[nodiscard]] Renderer& renderer() const { return *renderer_; }
    [[nodiscard]] gui::Gui& ui() { return gui_; }
    [[nodiscard]] bool minimized() const { return minimized_; }
    [[nodiscard]] std::optional<unsigned> retired_device_objects() const { return retired_device_objects_; }
    [[nodiscard]] FrameStatistics frame_statistics() const { return frame_statistics_; }

private:
    static LRESULT CALLBACK dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT message(UINT message, WPARAM wparam, LPARAM lparam);
    void init_context();
    void release_context();
    void release_graphics();
    void init_graphics(unsigned width, unsigned height);
    void recover_loss(HRESULT result);

    HINSTANCE instance_;
    Log& log_;
    RendererOptions options_;
    std::filesystem::path fonts_;
    features::PresentFrameRateSource frame_rate_source_;
    const features::FrameRate frame_rate_;
    gui::Gui gui_;
    win32::Input input_;
    HWND window_{};
    ATOM window_class_{};
    ImGuiContext* context_{};
    std::unique_ptr<Renderer> renderer_;
    TestScene scene_{TestScene::night};
    FrameStatistics frame_statistics_;
    std::optional<unsigned> retired_device_objects_;
    WINDOWPLACEMENT placement_{};
    unsigned queued_width_{}, queued_height_{};
    bool platform_ready_{}, render_ready_{}, verification_{}, reduced_motion_{};
    bool closed_{}, minimized_{}, fullscreen_{}, display_change_{};
};

void verify(Host& host, const std::filesystem::path& evidence, Log& log, VerificationOptions options,
            FrameRateFixture& frame_rate_source);
void verify_scaling(Host& host, const std::filesystem::path& evidence);
void verify_blur(Host& host, const std::filesystem::path& evidence);
void benchmark(Host& host, std::ostream& output, unsigned frames = 48, std::ostream* samples = nullptr,
               std::ostream* passes = nullptr);
void soak(Host& host, unsigned seconds, std::ostream& output, unsigned recovery_interval = 0);

} // namespace nfs::host
