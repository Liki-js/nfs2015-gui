#pragma once

#include "frame_gui.hpp"

#include <dxgi1_2.h>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace nfs { class Log; }

namespace nfs::host {

struct Pixels {
    unsigned width{}, height{};
    std::vector<unsigned char> rgba;
    void save(const std::filesystem::path& file) const;
};

enum class TestScene { night, contrast };

struct RendererOptions {
    bool warp{};
    bool debug{};
    bool disable_blur{};
    bool immediate_present{};
};

class Renderer {
public:
    Renderer(HWND window, unsigned width, unsigned height, RendererOptions options, Log& log);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    HRESULT resize(unsigned width, unsigned height);
    void draw_scene(float measured_time, TestScene scene);
    [[nodiscard]] dx11::FrameGuiResult draw_gui(gui::Gui& gui, bool effects,
                                               const dx11::FrameDiagnostics* diagnostics = nullptr);
    HRESULT present(bool test_only = false);
    [[nodiscard]] Pixels capture() const;
    [[nodiscard]] bool verify_context_restore(gui::Gui& gui);
    [[nodiscard]] unsigned debug_issues();
    [[nodiscard]] bool debug_layer() const { return debug_layer_; }
    [[nodiscard]] bool software() const { return software_; }
    [[nodiscard]] const std::string& adapter() const { return adapter_; }
    [[nodiscard]] ID3D11Device& device() const { return *device_.Get(); }
    [[nodiscard]] ID3D11DeviceContext& context() const { return *context_.Get(); }
    [[nodiscard]] unsigned width() const { return width_; }
    [[nodiscard]] unsigned height() const { return height_; }

private:
    void create_targets();

    Log& log_;
    dx11::ComPtr<ID3D11Device> device_;
    dx11::ComPtr<ID3D11DeviceContext> context_;
    dx11::ComPtr<IDXGISwapChain1> swap_chain_;
    dx11::ComPtr<ID3D11RenderTargetView> back_target_, scene_target_;
    std::unique_ptr<dx11::FullscreenPass> pass_;
    dx11::ComPtr<ID3D11PixelShader> sky_;
    std::unique_ptr<dx11::FrameGui> frame_gui_;
    unsigned width_{}, height_{};
    unsigned present_interval_{1};
    bool debug_layer_{}, software_{};
    std::string adapter_;
};

bool device_lost(HRESULT result);
std::optional<unsigned> live_graphics_objects(ID3D11Device& device);

} // namespace nfs::host
