#pragma once

#include "blur.hpp"
#include "blur_region.hpp"

#include <d3d11_1.h>

#include <memory>

namespace nfs { class Log; }
namespace nfs::gui { class Gui; class InputValidity; struct PanelGeometry; struct BlurImage; }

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

    // Keep an eligible local allocation while the frame size is being adjusted.
    // No private surface holds a reference to the swap chain or its views.
    void target_resized();
    // Releases private surfaces when the menu closes or the target is rejected.
    void reset_surfaces();

private:
    [[nodiscard]] gui::BlurImage filter(ID3D11RenderTargetView& target, DXGI_FORMAT format, float intensity,
                                        const gui::PanelGeometry& panel, const FrameDiagnostics* diagnostics);

    Log& log_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext1> context_;
    ComPtr<ID3DDeviceContextState> state_;
    std::unique_ptr<Blur> blur_;
    ComPtr<ID3D11Texture2D> sample_;
    ComPtr<ID3D11ShaderResourceView> sample_view_;
    D3D11_TEXTURE2D_DESC sample_desc_{};
    BlurRegion region_;
    bool blur_failed_{};
};

} // namespace nfs::dx11
