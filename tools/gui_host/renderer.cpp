#include "renderer.hpp"

#include "log.hpp"
#include "gui.hpp"
#include "shaders.hpp"

#include <d3dcompiler.h>
#include <d3d11sdklayers.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <stdexcept>

namespace nfs::host {
namespace {

using dx11::ComPtr;

std::string utf8(const wchar_t* text) {
    const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr);
    result.pop_back();
    return result;
}

} // namespace

bool device_lost(HRESULT result) {
    return result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET;
}

std::optional<unsigned> live_graphics_objects(ID3D11Device& device) {
    ComPtr<ID3D11Debug> debug;
    ComPtr<ID3D11InfoQueue> queue;
    if (FAILED(device.QueryInterface(IID_PPV_ARGS(&debug))) ||
        FAILED(device.QueryInterface(IID_PPV_ARGS(&queue)))) return std::nullopt;
    queue->ClearStoredMessages();
    constexpr auto flags = static_cast<D3D11_RLDO_FLAGS>(D3D11_RLDO_DETAIL | D3D11_RLDO_IGNORE_INTERNAL);
    check_hr(debug->ReportLiveDeviceObjects(flags), "Inspect live objects on retired D3D11 device");
    unsigned live = 0;
    const auto count = queue->GetNumStoredMessagesAllowedByRetrievalFilter();
    for (UINT64 index = 0; index < count; ++index) {
        SIZE_T size = 0;
        check_hr(queue->GetMessage(index, nullptr, &size), "Read live-object message size");
        std::vector<std::byte> bytes(size);
        auto* message = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
        check_hr(queue->GetMessage(index, message, &size), "Read live-object message");
        if (message->ID != D3D11_MESSAGE_ID_LIVE_DEVICE && message->ID != D3D11_MESSAGE_ID_LIVE_OBJECT_SUMMARY &&
            std::string_view(message->pDescription).contains("Live ")) {
            ++live;
        }
    }
    return live;
}

Renderer::Renderer(HWND window, unsigned width, unsigned height, RendererOptions options, Log& log)
    : log_(log), width_(width), height_(height), present_interval_(options.immediate_present ? 0u : 1u) {
    const auto create_device = [this](D3D_DRIVER_TYPE driver, bool debug) {
        constexpr D3D_FEATURE_LEVEL features[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | (debug ? D3D11_CREATE_DEVICE_DEBUG : 0u);
        const HRESULT result = D3D11CreateDevice(nullptr, driver, nullptr, flags, features, 2,
            D3D11_SDK_VERSION, device_.ReleaseAndGetAddressOf(), nullptr, context_.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result)) debug_layer_ = debug;
        return result;
    };

    auto type = options.warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE;
    HRESULT result = create_device(type, options.debug);
    if (FAILED(result) && options.debug) {
        log.warn("D3D11 debug device unavailable; retrying with the standard runtime");
        result = create_device(type, false);
    }
    if (FAILED(result) && !options.warp) {
        log.warn("Hardware D3D11 initialization failed; requesting WARP");
        type = D3D_DRIVER_TYPE_WARP;
        result = create_device(type, options.debug);
        if (FAILED(result) && options.debug) result = create_device(type, false);
    }
    check_hr(result, "Create D3D11 device");
    software_ = type == D3D_DRIVER_TYPE_WARP;

    ComPtr<IDXGIDevice> dxgi_device;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    check_hr(device_.As(&dxgi_device), "Query DXGI device");
    check_hr(dxgi_device->GetAdapter(&adapter), "Get DXGI adapter");
    DXGI_ADAPTER_DESC adapter_info{};
    check_hr(adapter->GetDesc(&adapter_info), "Read DXGI adapter");
    adapter_ = utf8(adapter_info.Description);
    log.info(std::format("D3D11 adapter: {}, feature level 0x{:X}, debug layer {}",
                        adapter_, static_cast<unsigned>(device_->GetFeatureLevel()), debug_layer_));
    check_hr(adapter->GetParent(IID_PPV_ARGS(&factory)), "Query DXGI factory");

    DXGI_SWAP_CHAIN_DESC1 swap{};
    swap.Width = width;
    swap.Height = height;
    swap.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swap.SampleDesc.Count = 1;
    swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap.BufferCount = 2;
    swap.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    check_hr(factory->CreateSwapChainForHwnd(device_.Get(), window, &swap, nullptr, nullptr, &swap_chain_),
             "Create flip-model swap chain");
    check_hr(factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER), "Configure Alt+Enter ownership");
    pass_ = std::make_unique<dx11::FullscreenPass>(*device_.Get());
    sky_ = dx11::FullscreenPass::pixel_shader(*device_.Get(), shaders::scene, "night_scene", "scene.hlsl");
    frame_gui_ = std::make_unique<dx11::FrameGui>(*context_.Get(), log, !options.disable_blur);
    if (options.disable_blur) log.info("Blur disabled by startup option; using translucent material");
    create_targets();
}

Renderer::~Renderer() {
    context_->ClearState();
    frame_gui_.reset();
    sky_.Reset();
    pass_.reset();
    scene_target_.Reset();
    back_target_.Reset();
    swap_chain_.Reset();
    context_->Flush();
    log_.info("Released the host swap chain, shader resources and blur surfaces");
}

void Renderer::create_targets() {
    ComPtr<ID3D11Texture2D> back;
    ComPtr<ID3D11RenderTargetView> target, scene;
    check_hr(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&back)), "Acquire swap-chain buffer");
    check_hr(device_->CreateRenderTargetView(back.Get(), nullptr, &target), "Create swap-chain RTV");
    D3D11_RENDER_TARGET_VIEW_DESC linear_output{};
    linear_output.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    linear_output.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    check_hr(device_->CreateRenderTargetView(back.Get(), &linear_output, &scene), "Create sRGB scene RTV");
    back_target_ = std::move(target);
    scene_target_ = std::move(scene);
    log_.info(std::format("Created {}x{} SDR swap-chain views", width_, height_));
}

HRESULT Renderer::resize(unsigned width, unsigned height) {
    if (width == 0 || height == 0) return S_FALSE;
    HRESULT result = S_OK;
    if (width != width_ || height != height_) {
        context_->ClearState();
        back_target_.Reset();
        scene_target_.Reset();
        frame_gui_->reset_surfaces();
        result = swap_chain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
        if (device_lost(result)) return result;
        if (SUCCEEDED(result)) {
            width_ = width;
            height_ = height;
        }
    } else if (back_target_ && scene_target_) {
        return S_FALSE;
    }
    try {
        create_targets();
    } catch (const HResultError& error) {
        if (device_lost(error.code())) return error.code();
        throw;
    }
    return result;
}

void Renderer::draw_scene(float measured_time, TestScene scene) {
    const float width = static_cast<float>(width_), height = static_cast<float>(height_);
    pass_->draw(*context_.Get(), *sky_.Get(), *scene_target_.Get(), width_, height_, nullptr,
                {width / height, measured_time, 1.0f / width, 1.0f / height, scene == TestScene::contrast ? 1.0f : 0.0f});
}

dx11::FrameGuiResult Renderer::draw_gui(gui::Gui& gui, bool effects, const dx11::FrameDiagnostics* diagnostics) {
    return frame_gui_->render(*back_target_.Get(), gui, effects, nullptr, diagnostics);
}

HRESULT Renderer::present(bool test_only) {
    return swap_chain_->Present(test_only ? 0u : present_interval_, test_only ? DXGI_PRESENT_TEST : 0u);
}

Pixels Renderer::capture() const {
    ComPtr<ID3D11Texture2D> target, staging;
    check_hr(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&target)), "Get readback buffer");
    D3D11_TEXTURE2D_DESC info{};
    target->GetDesc(&info);
    info.Usage = D3D11_USAGE_STAGING;
    info.BindFlags = 0;
    info.MiscFlags = 0;
    info.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check_hr(device_->CreateTexture2D(&info, nullptr, &staging), "Create capture staging texture");
    Pixels image{info.Width, info.Height, std::vector<unsigned char>(
                 static_cast<std::size_t>(info.Width) * info.Height * 4)};
    context_->CopyResource(staging.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check_hr(context_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read capture texture");
    const std::size_t row = static_cast<std::size_t>(info.Width) * 4;
    for (unsigned y = 0; y < info.Height; ++y) {
        const auto* data = static_cast<const unsigned char*>(mapped.pData) + static_cast<std::size_t>(y) * mapped.RowPitch;
        std::memcpy(image.rgba.data() + static_cast<std::size_t>(y) * row, data, row);
    }
    context_->Unmap(staging.Get(), 0);
    return image;
}

void Pixels::save(const std::filesystem::path& file) const {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    check_hr(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)),
             "Initialize WIC");
    check_hr(factory->CreateStream(&stream), "Create PNG stream");
    check_hr(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE), "Open PNG path");
    check_hr(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), "Create PNG encoder");
    check_hr(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "Initialize PNG encoder");
    check_hr(encoder->CreateNewFrame(&frame, nullptr), "Create PNG frame");
    check_hr(frame->Initialize(nullptr), "Initialize PNG frame");
    check_hr(frame->SetSize(width, height), "Set PNG dimensions");
    check_hr(frame->SetResolution(96, 96), "Set PNG resolution");
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    check_hr(frame->SetPixelFormat(&format), "Set PNG pixel layout");
    if (format != GUID_WICPixelFormat32bppBGRA) throw std::runtime_error("Unexpected PNG pixel layout");
    auto bgra = rgba;
    for (std::size_t byte = 0; byte < bgra.size(); byte += 4) {
        std::swap(bgra[byte], bgra[byte + 2]);
        bgra[byte + 3] = 255;
    }
    check_hr(frame->WritePixels(height, width * 4, static_cast<UINT>(bgra.size()), bgra.data()), "Encode PNG pixels");
    check_hr(frame->Commit(), "Commit PNG frame");
    check_hr(encoder->Commit(), "Commit PNG file");
}

bool Renderer::verify_context_restore(gui::Gui& gui) {
    constexpr std::string_view compute_source = "[numthreads(1, 1, 1)] void main() {}";
    ComPtr<ID3DBlob> code;
    check_hr(D3DCompile(compute_source.data(), compute_source.size(), "state_probe", nullptr, nullptr,
                        "main", "cs_5_0", 0, 0, &code, nullptr), "Compile state probe compute shader");
    ComPtr<ID3D11ComputeShader> compute;
    check_hr(device_->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &compute),
             "Create state probe compute shader");
    auto sample = dx11::make_surface(*device_.Get(), 8, 8, DXGI_FORMAT_R8G8B8A8_TYPELESS,
                                    DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    ComPtr<ID3D11Predicate> predicate;
    const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
    check_hr(device_->CreatePredicate(&query, &predicate), "Create state probe predicate");
    context_->Begin(predicate.Get());
    context_->End(predicate.Get());

    const D3D11_VIEWPORT initial{7, 9, 45, 63, 0.1f, 0.9f};
    context_->RSSetViewports(1, &initial);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    auto* exact_rtv = scene_target_.Get();
    context_->OMSetRenderTargets(1, &exact_rtv, nullptr);
    auto* bound_sample = sample.view.Get();
    context_->PSSetShaderResources(0, 1, &bound_sample);
    context_->CSSetShader(compute.Get(), nullptr, 0);
    context_->SetPredication(predicate.Get(), TRUE);

    ImGui_ImplDX11_NewFrame();
    gui.begin_frame(ImGui::GetIO().DeltaTime, false);
    const bool rendered = draw_gui(gui, false) == dx11::FrameGuiResult::blurred;

    UINT count = 1;
    D3D11_VIEWPORT ending{};
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11ComputeShader> ending_compute;
    ComPtr<ID3D11Predicate> ending_predicate;
    BOOL predicate_value{};
    context_->RSGetViewports(&count, &ending);
    context_->IAGetPrimitiveTopology(&topology);
    context_->OMGetRenderTargets(1, &target, nullptr);
    context_->PSGetShaderResources(0, 1, &view);
    context_->CSGetShader(&ending_compute, nullptr, nullptr);
    context_->GetPredication(&ending_predicate, &predicate_value);
    ID3D11ShaderResourceView* none = nullptr;
    context_->PSSetShaderResources(0, 1, &none);
    context_->CSSetShader(nullptr, nullptr, 0);
    context_->SetPredication(nullptr, FALSE);
    return rendered && count == 1 && std::memcmp(&initial, &ending, sizeof(initial)) == 0 &&
        topology == D3D11_PRIMITIVE_TOPOLOGY_LINELIST && target.Get() == exact_rtv && view.Get() == bound_sample &&
        ending_compute.Get() == compute.Get() && ending_predicate.Get() == predicate.Get() && predicate_value;
}

unsigned Renderer::debug_issues() {
    ComPtr<ID3D11InfoQueue> queue;
    if (FAILED(device_.As(&queue))) return 0;
    unsigned issues = 0;
    const auto count = queue->GetNumStoredMessagesAllowedByRetrievalFilter();
    for (UINT64 index = 0; index < count; ++index) {
        SIZE_T size = 0;
        if (FAILED(queue->GetMessage(index, nullptr, &size))) continue;
        std::vector<std::byte> bytes(size);
        auto* message = reinterpret_cast<D3D11_MESSAGE*>(bytes.data());
        if (FAILED(queue->GetMessage(index, message, &size))) continue;
        if (message->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) {
            ++issues;
            log_.warn(message->pDescription);
        }
    }
    queue->ClearStoredMessages();
    return issues;
}

} // namespace nfs::host
