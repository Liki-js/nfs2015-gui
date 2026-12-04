#pragma once

#include "settings.hpp"
#include "frame_rate.hpp"
#include "gui.hpp"
#include "frame_gui.hpp"
#include "imgui_input_adapter.hpp"

#include <d3d11_4.h>
#include <dxgi.h>

#include <chrono>
#include <filesystem>
#include <mutex>
#include <optional>

namespace nfs::game {

class WindowInput;

class FrameSession {
public:
    FrameSession(Log& log, std::filesystem::path fonts, std::filesystem::path settings_path,
                 LoadSettingsResult settings, const features::FrameRate& frame_rate);

    void bind(IDXGISwapChain& chain);
    void release_device() noexcept;
    void render(IDXGISwapChain& chain, HWND window, WindowInput& input);
    [[nodiscard]] bool bound() const { return device_.Get() != nullptr; }
    [[nodiscard]] bool can_transfer_owner() const {
        return !device_ || (!single_threaded_device_ && multithread_ && multithread_->GetMultithreadProtected());
    }
    [[nodiscard]] bool device_removed() const { return device_ && FAILED(device_->GetDeviceRemovedReason()); }
    [[nodiscard]] bool active() const { return gui_.visible() || gui_.visibility() >= 0.002f; }

private:
    using Clock = std::chrono::steady_clock;
    struct Presentation {
        gui::OutputGeometry geometry;
        gui::Extent client;
        input::GeometryRevision revision;
        float scale;
        bool modern_chain;
    };
    void init_renderer();
    void close_output();
    void queue_save();
    void report_menu();
    static void CALLBACK save_pending(PTP_CALLBACK_INSTANCE, void* context) noexcept;

    Log& log_;
    const std::filesystem::path fonts_;
    const std::filesystem::path settings_path_;
    const bool can_save_;
    const features::FrameRate& frame_rate_;
    gui::Gui gui_;
    ImGuiInputAdapter imgui_input_;
    ImGuiContext* imgui_{};
    bool gui_initialized_{};
    bool backend_ready_{};
    bool target_supported_{true};
    bool single_threaded_device_{};
    bool restore_multithread_{};
    dx11::ComPtr<ID3D11Device> device_;
    dx11::ComPtr<ID3D11DeviceContext> immediate_;
    dx11::ComPtr<ID3D11Multithread> multithread_;
    std::unique_ptr<dx11::FrameGui> pass_;

    Clock::time_point previous_frame_{};
    std::optional<Presentation> presentation_;
    UINT width_{}, height_{};
    DXGI_FORMAT format_{DXGI_FORMAT_UNKNOWN};
    std::uint64_t frames_{}, blurred_{};
    double total_ms_{}, max_ms_{};

    std::mutex save_mutex_;
    std::optional<Settings> pending_save_;
    bool save_queued_{};
};

} // namespace nfs::game
