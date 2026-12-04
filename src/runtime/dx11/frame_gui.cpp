#include "frame_gui.hpp"

#include "log.hpp"
#include "gui.hpp"

#include <imgui_impl_dx11.h>

#include <cmath>
#include <format>
#include <stdexcept>
#include <utility>

namespace nfs::dx11 {
namespace {

class ScopedContextState {
public:
    ScopedContextState(ID3D11DeviceContext1& context, ID3DDeviceContextState& state) : context_(context) {
        context_.SwapDeviceContextState(&state, &previous_);
    }

    ~ScopedContextState() {
        // The private state persists across frames and must release the borrowed RTV.
        context_.OMSetRenderTargets(0, nullptr, nullptr);
        context_.SwapDeviceContextState(previous_.Get(), nullptr);
    }

    ScopedContextState(const ScopedContextState&) = delete;
    ScopedContextState& operator=(const ScopedContextState&) = delete;

private:
    ID3D11DeviceContext1& context_;
    ComPtr<ID3DDeviceContextState> previous_;
};

} // namespace

FrameGui::FrameGui(ID3D11DeviceContext& immediate, Log& log, bool enable_blur) : log_(log) {
    if (immediate.GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
        throw std::invalid_argument("The in-frame GUI requires the immediate D3D11 context");
    }
    immediate.GetDevice(&device_);
    ComPtr<ID3D11Device1> device1;
    check_hr(device_.As(&device1), "Query D3D11.1 device for GUI state isolation");
    check_hr(immediate.QueryInterface(IID_PPV_ARGS(&context_)), "Query D3D11.1 immediate context");
    const auto level = device_->GetFeatureLevel();
    const UINT flags = (device_->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) != 0
        ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0u;
    check_hr(device1->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION,
        __uuidof(ID3D11Device), nullptr, &state_), "Create isolated D3D11 GUI state");

    if (enable_blur) {
        try {
            blur_ = std::make_unique<Blur>(*device_.Get());
        } catch (const std::exception& error) {
            log_.warn(std::format("Blur initialization failed, using translucent material: {}", error.what()));
        }
    }
}

FrameGuiResult FrameGui::render(ID3D11RenderTargetView& target, gui::Gui& gui, bool effects,
                                const gui::InputValidity* input, const FrameDiagnostics* diagnostics) {
    D3D11_RENDER_TARGET_VIEW_DESC output{};
    target.GetDesc(&output);
    ComPtr<ID3D11Device> target_device;
    target.GetDevice(&target_device);
    const auto display = ImGui::GetIO().DisplaySize;
    if (target_device.Get() != device_.Get() || output.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D ||
        output.Texture2D.MipSlice != 0 || display.x <= 0 || display.y <= 0 ||
        (output.Format != DXGI_FORMAT_R8G8B8A8_UNORM && output.Format != DXGI_FORMAT_B8G8R8A8_UNORM)) {
        ImGui::EndFrame();
        return FrameGuiResult::skipped;
    }

    const ScopedContextState scoped{*context_.Get(), *state_.Get()};
    const auto validity = input ? *input : gui::InputValidity{};
    const auto panel = gui.prepare_panel(validity);
    gui::BlurImage filtered;
    const bool blur_requested = gui.needs_blur() && std::isfinite(gui.settings().blur);
    if (blur_ && !blur_failed_ && blur_requested) {
        try {
            filtered = filter(target, output.Format, gui.settings().blur, panel, diagnostics);
        } catch (const HResultError& error) {
            reset_surfaces();
            blur_failed_ = true;
            log_.warn(std::format("Could not prepare frame blur, using translucent material: {}", error.what()));
        }
    } else if (sample_ && !blur_requested) {
        reset_surfaces();
    }

    if (diagnostics) diagnostics->mark(diagnostics->data, FrameStage::composite, true, 0);
    gui.draw_prepared(panel, filtered, effects, validity);
    ImGui::Render();
    auto* output_view = &target;
    context_->OMSetRenderTargets(1, &output_view, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    if (diagnostics) diagnostics->mark(diagnostics->data, FrameStage::composite, false, 0);
    return filtered.texture != ImTextureID_Invalid ? FrameGuiResult::blurred : FrameGuiResult::drawn;
}

gui::BlurImage FrameGui::filter(ID3D11RenderTargetView& target, DXGI_FORMAT format, float intensity,
                                const gui::PanelGeometry& panel, const FrameDiagnostics* diagnostics) {
    ComPtr<ID3D11Resource> resource;
    target.GetResource(&resource);
    ComPtr<ID3D11Texture2D> frame;
    check_hr(resource.As(&frame), "Read final D3D11 color texture");
    D3D11_TEXTURE2D_DESC info{};
    frame->GetDesc(&info);

    const auto& io = ImGui::GetIO();
    const auto display = io.DisplaySize;
    const auto scale = io.DisplayFramebufferScale;
    const auto left = static_cast<double>(panel.position.x) / display.x;
    const auto top = static_cast<double>(panel.position.y) / display.y;
    const bool maps_full_buffer = std::abs(display.x * scale.x - static_cast<float>(info.Width)) < 0.5f &&
                                  std::abs(display.y * scale.y - static_cast<float>(info.Height)) < 0.5f;
    const auto region = maps_full_buffer && (!diagnostics || !diagnostics->force_full_blur)
        ? blur_region(info.Width, info.Height, left, top, static_cast<double>(panel.size.x) / display.x,
                      static_cast<double>(panel.size.y) / display.y, 2 * max_blur_pairs + 2, region_)
        : BlurRegion{};
    const bool local = region.local();
    const unsigned copy_width = local ? region.x.source_extent : info.Width;
    const unsigned copy_height = local ? region.y.source_extent : info.Height;
    const bool rgba = format == DXGI_FORMAT_R8G8B8A8_UNORM;
    const auto typeless = rgba ? DXGI_FORMAT_R8G8B8A8_TYPELESS : DXGI_FORMAT_B8G8R8A8_TYPELESS;
    if (sample_ && (local != region_.local() || copy_width != sample_desc_.Width ||
                    copy_height != sample_desc_.Height || typeless != sample_desc_.Format)) {
        reset_surfaces();
    }
    region_ = region;
    if (!sample_) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = copy_width;
        desc.Height = copy_height;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = typeless;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> sample;
        if (diagnostics) check_hr(diagnostics->check_allocation(), "Create GPU frame sample");
        check_hr(device_->CreateTexture2D(&desc, nullptr, &sample), "Create GPU frame sample");
        if (diagnostics) diagnostics->texture_created(diagnostics->data, 4ull * copy_width * copy_height);

        D3D11_SHADER_RESOURCE_VIEW_DESC view_desc{};
        view_desc.Format = rgba ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        view_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view_desc.Texture2D.MipLevels = 1;
        ComPtr<ID3D11ShaderResourceView> view;
        if (diagnostics) check_hr(diagnostics->check_allocation(), "Create sRGB frame sample view");
        check_hr(device_->CreateShaderResourceView(sample.Get(), &view_desc, &view), "Create sRGB frame sample view");
        sample_ = std::move(sample);
        sample_view_ = std::move(view);
        sample_desc_ = desc;
    }

    const D3D11_BOX source{region.x.source_begin, region.y.source_begin, 0,
                           region.x.source_begin + copy_width, region.y.source_begin + copy_height, 1};
    if (diagnostics) diagnostics->mark(diagnostics->data, FrameStage::copy, true, 1ull * copy_width * copy_height);
    context_->CopySubresourceRegion(sample_.Get(), 0, 0, 0, 0, frame.Get(), 0, local ? &source : nullptr);
    if (diagnostics) diagnostics->mark(diagnostics->data, FrameStage::copy, false, 0);

    BlurDownsample mapping{};
    if (local) {
        mapping = {region.x.extent, region.y.extent,
                   {region.x.sample_offset(), region.y.sample_offset(), region.x.sample_scale(), region.y.sample_scale()}};
    }
    const auto* filtered = blur_->draw(*context_.Get(), *sample_view_.Get(), intensity, diagnostics,
                                      local ? &mapping : nullptr);
    if (!filtered) return {};
    const auto min = panel.position;
    const ImVec2 max{min.x + panel.size.x, min.y + panel.size.y};
    const auto uv = [&](ImVec2 position) -> ImVec2 {
        if (!local) return {position.x / display.x, position.y / display.y};
        return {region.x.texture_uv(position.x, display.x), region.y.texture_uv(position.y, display.y)};
    };
    return {reinterpret_cast<ImTextureID>(filtered), uv(min), uv(max)};
}

void FrameGui::target_resized() {
    if (!region_.local()) reset_surfaces();
    blur_failed_ = false;
}

void FrameGui::reset_surfaces() {
    sample_view_.Reset();
    sample_.Reset();
    if (blur_) blur_->reset_surfaces();
    region_ = {};
    blur_failed_ = false;
}

} // namespace nfs::dx11
