#pragma once

#include "capture.hpp"
#include "core/log.hpp"
#include "renderer/dx11/blur.hpp"

#include <dcomp.h>
#include <dxgi1_2.h>
#include <optional>
#include <vector>

struct ImDrawData;

namespace nfs::overlay {

struct PixelFrame {
    unsigned width{}, height{};
    // The capture is BGRA8. The overlay buffer's color channels are premultiplied.
    std::vector<unsigned char> bgra;
};

class Renderer {
public:
    Renderer(HWND window, unsigned width, unsigned height, Log& log, bool debug);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void resize(unsigned width, unsigned height);
    ID3D11ShaderResourceView* background(HWND target, const WindowGeometry& geometry, float strength);
    void stop_background();
    void draw(ImDrawData& data, bool present);
    [[nodiscard]] bool captured() const { return source_ != nullptr; }
    [[nodiscard]] unsigned long long captured_frames() const;
    [[nodiscard]] std::optional<unsigned> diagnostics();
    [[nodiscard]] PixelFrame snapshot(bool source);

private:
    void bind_back_buffer();

    Log& log_;
    dx11::ComPtr<ID3D11Device> device_;
    dx11::ComPtr<ID3D11DeviceContext> context_;
    dx11::ComPtr<IDXGIDevice> dxgi_;
    dx11::ComPtr<IDXGISwapChain1> swap_;
    dx11::ComPtr<IDCompositionDevice> composition_;
    dx11::ComPtr<IDCompositionTarget> target_;
    dx11::ComPtr<IDCompositionVisual> visual_;
    dx11::ComPtr<ID3D11RenderTargetView> view_;
    std::unique_ptr<dx11::Blur> blur_;
    std::unique_ptr<Capture> capture_;
    ID3D11ShaderResourceView* source_{};
    ID3D11ShaderResourceView* blurred_{};
    HWND source_window_{};
    unsigned width_{}, height_{};
    unsigned long long started_{}, blurred_frame_{};
    float blurred_strength_{};
    bool attempted_{}, reported_wait_{}, backend_ready_{};
};

} // namespace nfs::overlay
