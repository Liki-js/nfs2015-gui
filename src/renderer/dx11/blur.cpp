#include "blur.hpp"

#include "log.hpp"
#include "downsample.h"
#include "downsample_region.h"
#include "horizontal.h"
#include "vertical.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace nfs::dx11 {
namespace {

ShaderConstants make_kernel(float strength) {
    const float sigma = std::lerp(0.65f, 5.0f, strength);
    const int pairs = std::clamp(static_cast<int>(std::ceil(1.5f * sigma)), 1, max_blur_pairs);
    const auto weight = [sigma](float distance) {
        const float normalized = distance / sigma;
        return std::exp(-0.5f * normalized * normalized);
    };

    ShaderConstants result{};
    float sum = 1.0f;
    for (int pair = 0; pair < pairs; ++pair) {
        const float first = static_cast<float>(2 * pair + 1);
        const float near_weight = weight(first), far_weight = weight(first + 1.0f);
        const float combined = near_weight + far_weight;
        result[4 + pair * 2] = first + far_weight / combined;
        result[5 + pair * 2] = combined;
        sum += 2.0f * combined;
    }
    result[2] = 1.0f / sum;
    result[3] = static_cast<float>(pairs);
    for (int pair = 0; pair < pairs; ++pair) result[5 + pair * 2] /= sum;
    return result;
}

} // namespace

Blur::Blur(ID3D11Device& device)
    : device_(device), pass_(device),
      resize_(FullscreenPass::pixel_shader(device, dxbc_downsample, "Create downsample shader")),
      horizontal_(FullscreenPass::pixel_shader(device, dxbc_horizontal, "Create horizontal blur shader")),
      vertical_(FullscreenPass::pixel_shader(device, dxbc_vertical, "Create vertical blur shader")) {}

ID3D11ShaderResourceView* Blur::render(ID3D11DeviceContext& immediate,
                                     ID3D11ShaderResourceView& source, float intensity) {
    if (!std::isfinite(intensity) || intensity <= 0.0f ||
        immediate.GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) return nullptr;
    ComPtr<ID3D11Device> context_device;
    immediate.GetDevice(&context_device);
    if (context_device.Get() != &device_) return nullptr;
    if (!deferred_) check_hr(device_.CreateDeferredContext(0, &deferred_), "Create isolated blur context");

    auto* filtered = draw(*deferred_.Get(), source, intensity);
    if (!filtered) return nullptr;
    ComPtr<ID3D11CommandList> commands;
    check_hr(deferred_->FinishCommandList(FALSE, &commands), "Record blur passes");
    immediate.ExecuteCommandList(commands.Get(), TRUE);
    return filtered;
}

ID3D11ShaderResourceView* Blur::draw(ID3D11DeviceContext& context,
                                   ID3D11ShaderResourceView& source, float intensity,
                                   const FrameDiagnostics* diagnostics, const BlurDownsample* region) {
    if (!std::isfinite(intensity) || intensity <= 0.0f) return nullptr;
    if (&source == ping_.view.Get() || &source == pong_.view.Get()) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    source.GetDesc(&view);
    if (view.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || view.Texture2D.MostDetailedMip != 0 ||
        (view.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && view.Format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
         view.Format != DXGI_FORMAT_R16G16B16A16_FLOAT)) {
        return nullptr;
    }
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11Device> source_device, context_device;
    source.GetResource(&resource);
    if (FAILED(resource.As(&texture))) return nullptr;
    texture->GetDevice(&source_device);
    context.GetDevice(&context_device);
    if (source_device.Get() != &device_ || context_device.Get() != &device_) return nullptr;
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    if (desc.SampleDesc.Count != 1) return nullptr;

    const unsigned width = region ? region->width : (desc.Width + 1) / 2;
    const unsigned height = region ? region->height : (desc.Height + 1) / 2;
    if (region && !resize_region_) {
        resize_region_ = FullscreenPass::pixel_shader(device_, dxbc_downsample_region, "Create regional downsample shader");
    }
    if (!ping_.view || width_ != width || height_ != height) {
        constexpr auto format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        auto new_ping = make_surface(device_, width, height, format, format, diagnostics);
        auto new_pong = make_surface(device_, width, height, format, format, diagnostics);
        ping_ = std::move(new_ping);
        pong_ = std::move(new_pong);
        width_ = width;
        height_ = height;
    }

    const float strength = std::clamp(intensity / 100.0f, 0.0f, 1.0f);
    if (strength != kernel_strength_) {
        kernel_ = make_kernel(strength);
        kernel_strength_ = strength;
    }
    auto parameters = kernel_;
    parameters[0] = 1.0f / static_cast<float>(width);
    const auto draw_pass = [&](FrameStage stage, ID3D11PixelShader& shader, Surface& target,
                               ID3D11ShaderResourceView* input, const ShaderConstants& constants) {
        if (diagnostics) diagnostics->mark(diagnostics->data, stage, true, 1ull * width * height);
        pass_.draw(context, shader, *target.target.Get(), width, height, input, constants);
        if (diagnostics) diagnostics->mark(diagnostics->data, stage, false, 0);
    };
    auto* downsample = region ? resize_region_.Get() : resize_.Get();
    draw_pass(FrameStage::downsample, *downsample, ping_, &source, region ? region->coordinates : ShaderConstants{});
    draw_pass(FrameStage::horizontal, *horizontal_.Get(), pong_, ping_.view.Get(), parameters);
    parameters[0] = 0;
    parameters[1] = 1.0f / static_cast<float>(height);
    draw_pass(FrameStage::vertical, *vertical_.Get(), ping_, pong_.view.Get(), parameters);
    return ping_.view.Get();
}

void Blur::reset_surfaces() {
    ping_ = {};
    pong_ = {};
    width_ = height_ = 0;
}

} // namespace nfs::dx11
