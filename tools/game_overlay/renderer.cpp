#include "renderer.hpp"

#include <d3d11_4.h>
#include <d3d11sdklayers.h>
#include <imgui_impl_dx11.h>
#include <winrt/base.h>

#include <cstddef>
#include <cstring>
#include <format>
#include <stdexcept>

namespace nfs::overlay {
namespace {

using dx11::ComPtr;
constexpr auto format = DXGI_FORMAT_B8G8R8A8_UNORM;

} // namespace

Renderer::Renderer(HWND window, unsigned width, unsigned height, Log& log, bool debug)
    : log_(log), width_(width), height_(height) {
    const auto create_device = [&](D3D_DRIVER_TYPE driver, bool enable_debug) {
        constexpr D3D_FEATURE_LEVEL feature[]{D3D_FEATURE_LEVEL_11_0};
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | (enable_debug ? D3D11_CREATE_DEVICE_DEBUG : 0u);
        return D3D11CreateDevice(nullptr, driver, nullptr, flags, feature, 1, D3D11_SDK_VERSION,
            device_.ReleaseAndGetAddressOf(), nullptr, context_.ReleaseAndGetAddressOf());
    };
    HRESULT status = create_device(D3D_DRIVER_TYPE_HARDWARE, debug);
    if (FAILED(status) && debug) {
        log_.warn("D3D11 debug device unavailable; retrying with the standard runtime.");
        status = create_device(D3D_DRIVER_TYPE_HARDWARE, false);
    }
    if (FAILED(status)) {
        log_.warn("Hardware D3D11 is unavailable for the overlay. Trying WARP.");
        status = create_device(D3D_DRIVER_TYPE_WARP, false);
    }
    check_hr(status, "Create the overlay's D3D11 device");
    ComPtr<ID3D11Multithread> threading;
    if (SUCCEEDED(context_.As(&threading))) threading->SetMultithreadProtected(TRUE);
    check_hr(device_.As(&dxgi_), "Query the overlay's DXGI device");
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    check_hr(dxgi_->GetAdapter(&adapter), "Get the overlay's DXGI adapter");
    check_hr(adapter->GetParent(IID_PPV_ARGS(&factory)), "Get the composition swap-chain factory");

    DXGI_SWAP_CHAIN_DESC1 swap{};
    swap.Width = width;
    swap.Height = height;
    swap.Format = format;
    swap.SampleDesc.Count = 1;
    swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap.BufferCount = 2;
    swap.Scaling = DXGI_SCALING_STRETCH;
    swap.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    swap.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    check_hr(factory->CreateSwapChainForComposition(device_.Get(), &swap, nullptr, &swap_), "Create the transparent swap chain");
    check_hr(DCompositionCreateDevice(dxgi_.Get(), IID_PPV_ARGS(&composition_)), "Create a DirectComposition device");
    check_hr(composition_->CreateTargetForHwnd(window, TRUE, &target_), "Bind DirectComposition to the overlay window");
    check_hr(composition_->CreateVisual(&visual_), "Create the overlay's DirectComposition visual");
    check_hr(visual_->SetContent(swap_.Get()), "Bind the overlay swap chain");
    check_hr(target_->SetRoot(visual_.Get()), "Set the overlay root visual");
    check_hr(composition_->Commit(), "Commit the overlay visual");
    bind_back_buffer();
    try {
        blur_ = std::make_unique<dx11::Blur>(*device_.Get());
    } catch (const std::exception& error) {
        log_.warn(std::format("The shared blur shader failed to initialize. Translucent material enabled. {}", error.what()));
    }
    backend_ready_ = ImGui_ImplDX11_Init(device_.Get(), context_.Get());
    if (!backend_ready_) throw std::runtime_error("Could not initialize the DX11 ImGui renderer.");
    log_.info(std::format("Initialized the overlay's premultiplied DX11 swap chain at {}x{}.", width, height));
}

Renderer::~Renderer() {
    stop_background();
    if (backend_ready_) ImGui_ImplDX11_Shutdown();
    context_->ClearState();
    if (SUCCEEDED(target_->SetRoot(nullptr))) composition_->Commit();
    context_->Flush();
}

void Renderer::bind_back_buffer() {
    ComPtr<ID3D11Texture2D> back;
    check_hr(swap_->GetBuffer(0, IID_PPV_ARGS(&back)), "Get the overlay back buffer");
    check_hr(device_->CreateRenderTargetView(back.Get(), nullptr, &view_), "Create the overlay render target");
}

void Renderer::resize(unsigned width, unsigned height) {
    if (width == width_ && height == height_) return;
    context_->OMSetRenderTargets(0, nullptr, nullptr);
    view_.Reset();
    check_hr(swap_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0), "Resize the overlay swap chain");
    bind_back_buffer();
    width_ = width;
    height_ = height;
    log_.info(std::format("Overlay client resized to {}x{}.", width, height));
}

ID3D11ShaderResourceView* Renderer::background(HWND target, const WindowGeometry& geometry, float strength) {
    if (!blur_ || strength <= 0) {
        stop_background();
        return nullptr;
    }
    if (target != source_window_) {
        stop_background();
        source_window_ = target;
    }
    try {
        if (!attempted_) {
            attempted_ = true;
            started_ = GetTickCount64();
            capture_ = std::make_unique<Capture>(target, *dxgi_.Get());
            log_.info("Started Windows Graphics Capture for the target window.");
        }
        if (!capture_) return nullptr;
        const bool ready_before = captured();
        source_ = capture_->sample(*device_.Get(), *context_.Get(), geometry);
        if (source_) {
            if (!ready_before) log_.info("The Windows Graphics Capture frame matches the target client area.");
            const auto frame = capture_->frames();
            if (!blurred_ || blurred_frame_ != frame || blurred_strength_ != strength) {
                blurred_ = blur_->render(*context_.Get(), *source_, strength);
                blurred_frame_ = frame;
                blurred_strength_ = strength;
            }
            return blurred_;
        }
        if (!reported_wait_ && GetTickCount64() - started_ >= 1800) {
            reported_wait_ = true;
            log_.warn("No matching capture frame yet. The menu is using translucent material.");
        }
        return nullptr;
    } catch (const winrt::hresult_error& error) {
        log_.warn(std::format("Windows Graphics Capture ended. Translucent material enabled. {}",
                              winrt::to_string(error.message())));
    } catch (const HResultError& error) {
        if (error.code() == DXGI_ERROR_DEVICE_REMOVED || error.code() == DXGI_ERROR_DEVICE_RESET) throw;
        log_.warn(std::format("The overlay backdrop is unavailable. {}", error.what()));
    } catch (const std::exception& error) {
        log_.warn(std::format("The overlay backdrop is unavailable. {}", error.what()));
    }
    source_ = blurred_ = nullptr;
    capture_.reset();
    blur_->reset_surfaces();
    return nullptr;
}

void Renderer::stop_background() {
    if (!source_window_) return;
    source_ = blurred_ = nullptr;
    capture_.reset();
    source_window_ = nullptr;
    attempted_ = false;
    reported_wait_ = false;
    if (blur_) blur_->reset_surfaces();
    log_.info("Released the background capture and intermediate textures.");
}

void Renderer::draw(ImDrawData& data, bool present) {
    constexpr float transparent[4]{};
    auto* target = view_.Get();
    context_->OMSetRenderTargets(1, &target, nullptr);
    context_->ClearRenderTargetView(target, transparent);
    ImGui_ImplDX11_RenderDrawData(&data);
    if (present) check_hr(swap_->Present(1, 0), "Present the overlay");
}

unsigned long long Renderer::captured_frames() const { return capture_ ? capture_->frames() : 0; }

std::optional<unsigned> Renderer::diagnostics() {
    ComPtr<ID3D11InfoQueue> queue;
    if (FAILED(device_.As(&queue))) return std::nullopt;
    unsigned problems = 0;
    const auto count = queue->GetNumStoredMessagesAllowedByRetrievalFilter();
    for (UINT64 i = 0; i < count; ++i) {
        SIZE_T size{};
        check_hr(queue->GetMessage(i, nullptr, &size), "Read a DX11 diagnostic size");
        std::vector<std::byte> bytes(size);
        auto* item = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
        check_hr(queue->GetMessage(i, item, &size), "Read a DX11 diagnostic");
        if (item->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) {
            ++problems;
            log_.warn(item->pDescription);
        }
    }
    queue->ClearStoredMessages();
    return problems;
}

PixelFrame Renderer::snapshot(bool source) {
    ComPtr<ID3D11Texture2D> buffer, staging;
    if (source) {
        if (!source_) return {};
        ComPtr<ID3D11Resource> resource;
        source_->GetResource(&resource);
        check_hr(resource.As(&buffer), "Read the captured BGRA8 texture");
    } else {
        check_hr(swap_->GetBuffer(0, IID_PPV_ARGS(&buffer)), "Read the composed overlay texture");
    }
    D3D11_TEXTURE2D_DESC description{};
    buffer->GetDesc(&description);
    description.Format = format;
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.MiscFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check_hr(device_->CreateTexture2D(&description, nullptr, &staging), "Create a verification readback texture");
    const std::size_t pitch = static_cast<std::size_t>(description.Width) * 4;
    PixelFrame pixels{description.Width, description.Height, std::vector<unsigned char>(pitch * description.Height)};
    context_->CopyResource(staging.Get(), buffer.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check_hr(context_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read the verification pixels");
    const auto* base = static_cast<const unsigned char*>(mapped.pData);
    for (unsigned y = 0; y < pixels.height; ++y) {
        std::memcpy(pixels.bgra.data() + y * pitch, base + static_cast<std::size_t>(y) * mapped.RowPitch, pitch);
    }
    context_->Unmap(staging.Get(), 0);
    return pixels;
}

} // namespace nfs::overlay
