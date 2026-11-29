#include "renderer/dx11/pass.hpp"

#include "core/log.hpp"
#include "shaders.hpp"

#include <d3dcompiler.h>
#include <format>
#include <stdexcept>

namespace nfs::dx11 {
namespace {

ComPtr<ID3DBlob> compile(std::string_view source, const char* entry, const char* target, const char* file) {
    ComPtr<ID3DBlob> output, diagnostics;
    const HRESULT result = D3DCompile(source.data(), source.size(), file, nullptr, nullptr, entry, target,
                                      D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
                                      0, &output, &diagnostics);
    if (FAILED(result) && diagnostics) {
        throw std::runtime_error(std::format("{} / {}: {}", file, entry,
                                 static_cast<const char*>(diagnostics->GetBufferPointer())));
    }
    check_hr(result, "Compile shader");
    return output;
}

} // namespace

Surface make_surface(ID3D11Device& device, unsigned width, unsigned height,
                     DXGI_FORMAT texture_format, DXGI_FORMAT color_view_format) {
    Surface result;
    D3D11_TEXTURE2D_DESC texture{};
    texture.Width = width;
    texture.Height = height;
    texture.MipLevels = 1;
    texture.ArraySize = 1;
    texture.Format = texture_format;
    texture.SampleDesc.Count = 1;
    texture.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    check_hr(device.CreateTexture2D(&texture, nullptr, &result.texture), "Create color texture");
    D3D11_RENDER_TARGET_VIEW_DESC target{};
    target.Format = color_view_format;
    target.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    check_hr(device.CreateRenderTargetView(result.texture.Get(), &target, &result.target), "Create surface RTV");
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.Format = color_view_format;
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    view.Texture2D.MipLevels = 1;
    check_hr(device.CreateShaderResourceView(result.texture.Get(), &view, &result.view), "Create surface SRV");
    return result;
}

FullscreenPass::FullscreenPass(ID3D11Device& device) {
    const auto blob = compile(shaders::fullscreen, "vertex", "vs_5_0", "fullscreen.hlsl");
    check_hr(device.CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vertex_),
             "Create fullscreen vertex shader");
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxAnisotropy = 1;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    check_hr(device.CreateSamplerState(&sampler, &sampler_), "Create linear clamp sampler");

    D3D11_RASTERIZER_DESC rasterizer{};
    rasterizer.FillMode = D3D11_FILL_SOLID;
    rasterizer.CullMode = D3D11_CULL_NONE;
    rasterizer.DepthClipEnable = TRUE;
    check_hr(device.CreateRasterizerState(&rasterizer, &rasterizer_), "Create fullscreen rasterizer");

    D3D11_BUFFER_DESC constants{};
    constants.ByteWidth = sizeof(ShaderConstants);
    constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    check_hr(device.CreateBuffer(&constants, nullptr, &parameters_), "Create fullscreen shader constants");
}

ComPtr<ID3D11PixelShader> FullscreenPass::pixel_shader(ID3D11Device& device, std::string_view source,
                                                     const char* name, const char* file) {
    const auto blob = compile(source, name, "ps_5_0", file);
    ComPtr<ID3D11PixelShader> shader;
    check_hr(device.CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &shader), name);
    return shader;
}

void FullscreenPass::draw(ID3D11DeviceContext& context, ID3D11PixelShader& pixel, ID3D11RenderTargetView& target,
                          unsigned width, unsigned height, ID3D11ShaderResourceView* source,
                          const ShaderConstants& parameters) const {
    const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
    context.RSSetViewports(1, &viewport);
    context.RSSetState(rasterizer_.Get());
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.VSSetShader(vertex_.Get(), nullptr, 0);
    context.HSSetShader(nullptr, nullptr, 0);
    context.DSSetShader(nullptr, nullptr, 0);
    context.GSSetShader(nullptr, nullptr, 0);
    context.PSSetShader(&pixel, nullptr, 0);
    context.OMSetDepthStencilState(nullptr, 0);
    context.OMSetBlendState(nullptr, nullptr, ~0u);
    auto* output = &target;
    context.OMSetRenderTargets(1, &output, nullptr);
    context.UpdateSubresource(parameters_.Get(), 0, nullptr, parameters.data(), 0, 0);
    auto* constants = parameters_.Get();
    context.PSSetConstantBuffers(0, 1, &constants);
    auto* sampler = sampler_.Get();
    context.PSSetSamplers(0, 1, &sampler);
    context.PSSetShaderResources(0, 1, &source);
    context.Draw(3, 0);
    ID3D11ShaderResourceView* empty = nullptr;
    context.PSSetShaderResources(0, 1, &empty);
}

} // namespace nfs::dx11
