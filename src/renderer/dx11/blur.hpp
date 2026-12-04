#pragma once

#include "pass.hpp"
#include "frame_diagnostics.hpp"

namespace nfs::dx11 {

inline constexpr int max_blur_pairs = 8;

struct BlurDownsample {
    unsigned width, height;
    ShaderConstants coordinates;
};

class Blur {
public:
    explicit Blur(ID3D11Device& device);

    // Source is a single-sample, full-size color SRV that samples in linear light.
    // Complete any scene pass and unbind its RTV before calling. Output is borrowed
    // until resize, destruction or next render, and is encoded for an SDR UNORM target.
    // Incompatible sources return nullptr so the caller can use the material fill.
    [[nodiscard]] ID3D11ShaderResourceView* render(ID3D11DeviceContext& immediate,
                                                 ID3D11ShaderResourceView& source, float intensity);
    // Same filter on a context whose state is managed by the caller.
    [[nodiscard]] ID3D11ShaderResourceView* draw(ID3D11DeviceContext& context,
                                               ID3D11ShaderResourceView& source, float intensity,
                                               const FrameDiagnostics* diagnostics = nullptr,
                                               const BlurDownsample* region = nullptr);
    void reset_surfaces();

private:
    ID3D11Device& device_;
    FullscreenPass pass_;
    ComPtr<ID3D11DeviceContext> deferred_;
    ComPtr<ID3D11PixelShader> resize_, resize_region_, horizontal_, vertical_;
    Surface ping_, pong_;
    ShaderConstants kernel_{};
    float kernel_strength_{-1.0f};
    unsigned width_{}, height_{};
};

} // namespace nfs::dx11
