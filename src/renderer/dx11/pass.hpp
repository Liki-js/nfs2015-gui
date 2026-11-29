#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <string_view>

namespace nfs::dx11 {

using Microsoft::WRL::ComPtr;
using ShaderConstants = std::array<float, 20>;

struct Surface {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> view;
};

Surface make_surface(ID3D11Device& device, unsigned width, unsigned height,
                     DXGI_FORMAT texture_format, DXGI_FORMAT color_view_format);

class FullscreenPass {
public:
    explicit FullscreenPass(ID3D11Device& device);

    static ComPtr<ID3D11PixelShader> pixel_shader(ID3D11Device& device, std::string_view source,
                                                  const char* name, const char* file);
    // Deliberately sets pipeline state on its supplied context. Use an owned context or a command list.
    void draw(ID3D11DeviceContext& context, ID3D11PixelShader& pixel, ID3D11RenderTargetView& target,
              unsigned width, unsigned height, ID3D11ShaderResourceView* source = nullptr,
              const ShaderConstants& parameters = {}) const;

private:
    ComPtr<ID3D11VertexShader> vertex_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11RasterizerState> rasterizer_;
    ComPtr<ID3D11Buffer> parameters_;
};

} // namespace nfs::dx11
