#include "capture.hpp"

#include <dxgi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <stdexcept>

namespace nfs::overlay {
namespace wgc = winrt::Windows::Graphics::Capture;
namespace directx = winrt::Windows::Graphics::DirectX;
namespace graphics = winrt::Windows::Graphics;
using Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;

namespace {

constexpr auto capture_format = directx::DirectXPixelFormat::B8G8R8A8UIntNormalized;
constexpr int buffers = 2;

} // namespace

struct Capture::State {
    directx::Direct3D11::IDirect3DDevice bridge{nullptr};
    wgc::GraphicsCaptureItem item{nullptr};
    wgc::Direct3D11CaptureFramePool pool{nullptr};
    wgc::GraphicsCaptureSession session{nullptr};
    graphics::SizeInt32 size{};
    dx11::Surface source;
    unsigned width{}, height{};
    unsigned long long frame_count{};
    RECT last_crop{};
    bool ready{};
};

Capture::Capture(HWND target, IDXGIDevice& dxgi) : state_(std::make_unique<State>()) {
    if (!wgc::GraphicsCaptureSession::IsSupported()) throw std::runtime_error("Windows Graphics Capture is unavailable");
    auto& s = *state_;
    winrt::com_ptr<::IInspectable> bridge;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(&dxgi, bridge.put()));
    s.bridge = bridge.as<directx::Direct3D11::IDirect3DDevice>();
    const auto factory = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    winrt::check_hresult(factory->CreateForWindow(target, winrt::guid_of<wgc::IGraphicsCaptureItem>(),
                                                    winrt::put_abi(s.item)));
    s.size = s.item.Size();
    if (s.size.Width <= 0 || s.size.Height <= 0) throw std::runtime_error("The source window has no capturable extent");
    s.pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(s.bridge, capture_format, buffers, s.size);
    s.session = s.pool.CreateCaptureSession(s.item);
    if (const auto cursor_control = s.session.try_as<wgc::IGraphicsCaptureSession2>()) {
        cursor_control.IsCursorCaptureEnabled(false);
    }
    s.session.StartCapture();
}

Capture::~Capture() {
    try {
        if (state_->session) state_->session.Close();
    } catch (const winrt::hresult_error&) {
        // Windows can end a capture while its source window is closing.
    }
    try {
        if (state_->pool) state_->pool.Close();
    } catch (const winrt::hresult_error&) {
    }
}

ID3D11ShaderResourceView* Capture::sample(ID3D11Device& device, ID3D11DeviceContext& context,
                                          const WindowGeometry& geometry) {
    auto& s = *state_;
    if (const auto expected = client_crop(geometry, s.size.Width, s.size.Height);
        !expected || !EqualRect(&s.last_crop, &*expected)) s.ready = false;

    // Limit draining to the configured queue depth. Copy the latest complete frame.
    wgc::Direct3D11CaptureFrame frame{nullptr};
    for (int i = 0; i < buffers; ++i) {
        auto next = s.pool.TryGetNextFrame();
        if (!next) break;
        frame = std::move(next);
    }
    if (!frame) return s.ready ? s.source.view.Get() : nullptr;
    const auto size = frame.ContentSize();
    if (size.Width <= 0 || size.Height <= 0) {
        s.ready = false;
        return nullptr;
    }
    if (size.Width != s.size.Width || size.Height != s.size.Height) {
        s.ready = false;
        frame = nullptr;
        s.pool.Recreate(s.bridge, capture_format, buffers, size);
        s.size = size;
        return nullptr;
    }
    const auto crop = client_crop(geometry, size.Width, size.Height);
    if (!crop) return nullptr;
    dx11::ComPtr<ID3D11Texture2D> texture;
    const auto surface = frame.Surface().as<IDirect3DDxgiInterfaceAccess>();
    winrt::check_hresult(surface->GetInterface(IID_PPV_ARGS(&texture)));
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM ||
        static_cast<unsigned>(crop->right) > desc.Width || static_cast<unsigned>(crop->bottom) > desc.Height) {
        s.ready = false;
        return nullptr;
    }
    if (!s.source.view || s.width != geometry.width() || s.height != geometry.height()) {
        s.source = dx11::make_surface(device, geometry.width(), geometry.height(), DXGI_FORMAT_B8G8R8A8_TYPELESS,
                                      DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
        s.width = geometry.width();
        s.height = geometry.height();
    }
    const D3D11_BOX source_box{static_cast<unsigned>(crop->left), static_cast<unsigned>(crop->top), 0,
                               static_cast<unsigned>(crop->right), static_cast<unsigned>(crop->bottom), 1};
    context.CopySubresourceRegion(s.source.texture.Get(), 0, 0, 0, 0, texture.Get(), 0, &source_box);
    s.last_crop = *crop;
    s.ready = true;
    ++s.frame_count;
    return s.source.view.Get();
}

unsigned long long Capture::frames() const { return state_->frame_count; }

} // namespace nfs::overlay
