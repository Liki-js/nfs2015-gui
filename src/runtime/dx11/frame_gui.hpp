#pragma once

#include "blur.hpp"

#include <d3d11_1.h>

#include <memory>

namespace nfs { class Log; }
namespace nfs::gui { class Gui; class InputValidity; }

namespace nfs::dx11 {

enum class FrameGuiResult { skipped, drawn, blurred };

class FrameGui {
public:
    FrameGui(ID3D11DeviceContext& immediate, Log& log, bool enable_blur);
    FrameGui(const FrameGui&) = delete;
    FrameGui& operator=(const FrameGui&) = delete;

    // Run on the render thread after the final scene draw. The active ImGui frame
    // and its DX11 backend must use this target's dimensions and immediate context.
    // The caller owns the single-sample SDR UNORM target and swap chain. The target
    // is borrowed for this call. The pass ends the ImGui frame and restores D3D11 state.
    [[nodiscard]] FrameGuiResult render(ID3D11RenderTargetView& target, gui::Gui& gui, bool effects,
                                        const gui::InputValidity* input = nullptr,
                                        const FrameDiagnostics* diagnostics = nullptr);

    // Releases private surfaces. A resize does not require rebinding this pass.
    void reset_surfaces();

private:
    [[nodiscard]] ID3D11ShaderResourceView* filter(ID3D11RenderTargetView& target, DXGI_FORMAT format,
                                                 float intensity, const FrameDiagnostics* diagnostics);

    Log& log_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext1> context_;
    ComPtr<ID3DDeviceContextState> state_;
    std::unique_ptr<Blur> blur_;
    ComPtr<ID3D11Texture2D> sample_;
    ComPtr<ID3D11ShaderResourceView> sample_view_;
    D3D11_TEXTURE2D_DESC sample_desc_{};
    bool blur_failed_{};
};

} // namespace nfs::dx11
