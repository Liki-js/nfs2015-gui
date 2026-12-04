#include "frame_session.hpp"
#include "settings_storage.hpp"

#include "log.hpp"
#include "window_coordinates.hpp"
#include "window_input.hpp"

#include <imgui_impl_dx11.h>
#include <dxgi1_3.h>

#include <algorithm>
#include <format>
#include <utility>

namespace nfs::game {
namespace {

class ImGuiScope {
public:
    explicit ImGuiScope(ImGuiContext* context) : previous_(ImGui::GetCurrentContext()) {
        ImGui::SetCurrentContext(context);
    }
    ~ImGuiScope() { ImGui::SetCurrentContext(previous_); }
    ImGuiScope(const ImGuiScope&) = delete;
    ImGuiScope& operator=(const ImGuiScope&) = delete;
private:
    ImGuiContext* previous_;
};

class ContextLock {
public:
    explicit ContextLock(ID3D11Multithread* context) : context_(context) {
        if (context_) context_->Enter();
    }
    ~ContextLock() { if (context_) context_->Leave(); }
    ContextLock(const ContextLock&) = delete;
    ContextLock& operator=(const ContextLock&) = delete;
private:
    ID3D11Multithread* context_;
};

bool uses_sdr_target(const D3D11_TEXTURE2D_DESC& target) {
    return target.SampleDesc.Count == 1 && target.ArraySize == 1 && target.MipLevels == 1 &&
        (target.Format == DXGI_FORMAT_R8G8B8A8_UNORM || target.Format == DXGI_FORMAT_B8G8R8A8_UNORM);
}

// The HWND client and fullscreen DesktopCoordinates are in the desktop
// source space. Scaling by the monitor/driver after that space affects both
// the frame and the system pointer.
struct SwapChainOutput {
    gui::OutputGeometry geometry;
    DXGI_SWAP_EFFECT swap_effect;
    bool fullscreen;
    bool modern_chain;
};

std::optional<SwapChainOutput> sample_output(IDXGISwapChain& chain, HWND window, const RECT& client,
                                            gui::Extent buffer) {
    DXGI_SWAP_CHAIN_DESC desc{};
    BOOL fullscreen{};
    if (FAILED(chain.GetDesc(&desc)) || desc.OutputWindow != window ||
        FAILED(chain.GetFullscreenState(&fullscreen, nullptr)) ||
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0) return std::nullopt;
    const gui::Extent client_size{static_cast<float>(client.right), static_cast<float>(client.bottom)};
    auto output_size = client_size;
    gui::Point origin{};
    const bool legacy = desc.SwapEffect == DXGI_SWAP_EFFECT_DISCARD || desc.SwapEffect == DXGI_SWAP_EFFECT_SEQUENTIAL;
    if (!legacy) {
        dx11::ComPtr<IDXGISwapChain2> modern;
        DXGI_SWAP_CHAIN_DESC1 info{};
        DXGI_MODE_ROTATION rotation{};
        UINT source_width{}, source_height{};
        if (FAILED(chain.QueryInterface(IID_PPV_ARGS(&modern))) || FAILED(modern->GetDesc1(&info)) ||
            FAILED(modern->GetRotation(&rotation)) || rotation != DXGI_MODE_ROTATION_IDENTITY ||
            FAILED(modern->GetSourceSize(&source_width, &source_height)) ||
            source_width != static_cast<UINT>(buffer.width) || source_height != static_cast<UINT>(buffer.height)) {
            return std::nullopt;
        }
        if (!fullscreen && info.Scaling == DXGI_SCALING_NONE) {
            if (buffer.width > client_size.width || buffer.height > client_size.height) return std::nullopt;
            output_size = buffer;
        } else if (info.Scaling != DXGI_SCALING_STRETCH) {
            return std::nullopt;
        }
    }

    if (fullscreen) {
        dx11::ComPtr<IDXGIOutput> output;
        DXGI_OUTPUT_DESC monitor{};
        POINT first{}, last{client.right, client.bottom};
        if (FAILED(chain.GetFullscreenState(&fullscreen, &output)) || !fullscreen || !output ||
            FAILED(output->GetDesc(&monitor)) || !monitor.AttachedToDesktop) return std::nullopt;
        const WindowCoordinates coordinates{window};
        if (!coordinates.valid() || !ClientToScreen(window, &first) || !ClientToScreen(window, &last)) {
            return std::nullopt;
        }
        const auto& bounds = monitor.DesktopCoordinates;
        if (first.x != bounds.left || first.y != bounds.top || last.x != bounds.right || last.y != bounds.bottom) {
            return std::nullopt;
        }
        if (buffer != client_size) {
            if (desc.BufferDesc.Scaling == DXGI_MODE_SCALING_CENTERED &&
                buffer.width <= client_size.width && buffer.height <= client_size.height) {
                origin = {std::floor((client_size.width - buffer.width) * 0.5f),
                          std::floor((client_size.height - buffer.height) * 0.5f)};
                output_size = buffer;
            } else if (desc.BufferDesc.Scaling != DXGI_MODE_SCALING_STRETCHED) {
                return std::nullopt;
            }
        }
    }

    // Bitblt HWND chains fill the client. In exclusive mode the active output
    // and DXGI mode scaling determine where the full buffer is presented.
    return SwapChainOutput{{buffer, {origin, output_size}}, desc.SwapEffect, fullscreen != FALSE, !legacy};
}

} // namespace

FrameSession::FrameSession(Log& log, std::filesystem::path fonts, std::filesystem::path settings_path,
                           LoadSettingsResult settings, const features::FrameRate& frame_rate)
    : log_(log), fonts_(std::move(fonts)), settings_path_(std::move(settings_path)),
      can_save_(settings.status != SettingsStatus::unreadable && settings.status != SettingsStatus::unsupported),
      frame_rate_(frame_rate), gui_(settings.settings) {
    gui_.hide_immediately();
    imgui_input_ = {};
    gui_.set_frame_rate(features::FrameRateStatus::unavailable);
}

void FrameSession::bind(IDXGISwapChain& chain) {
    dx11::ComPtr<ID3D11Device> device;
    check_hr(chain.GetDevice(IID_PPV_ARGS(&device)), "Get the swap chain's D3D11 device");
    if (device.Get() == device_.Get()) return;
    check_hr(device->GetDeviceRemovedReason(), "Check the replacement D3D11 device");
    release_device();

    dx11::ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(&context);
    if (!context) throw std::runtime_error("The D3D11 device has no immediate context");
    dx11::ComPtr<ID3D11Device1> device1;
    dx11::ComPtr<ID3D11DeviceContext1> context1;
    check_hr(device.As(&device1), "Query the game's D3D11.1 device");
    check_hr(context.As(&context1), "Query the game's D3D11.1 immediate context");
    const auto flags = device->GetCreationFlags();
    single_threaded_device_ = (flags & D3D11_CREATE_DEVICE_SINGLETHREADED) != 0;
    dx11::ComPtr<ID3D11Multithread> multithread;
    bool already_protected = false;
    if (!single_threaded_device_) {
        check_hr(context.As(&multithread), "Query D3D11 context serialization");
        already_protected = multithread->SetMultithreadProtected(TRUE) != FALSE;
        if (!multithread->GetMultithreadProtected()) {
            throw std::runtime_error("The game's immediate context cannot be locked");
        }
    }

    device_ = std::move(device);
    immediate_ = std::move(context);
    multithread_ = std::move(multithread);
    restore_multithread_ = multithread_ && !already_protected;
    try {
        log_.info(std::format(
            "D3D11 immediate context {} feature_level=0x{:X} creation_flags=0x{:X} multithread_protected={} previous={}",
            static_cast<void*>(immediate_.Get()), static_cast<unsigned>(device_->GetFeatureLevel()),
            flags, multithread_.Get() != nullptr, already_protected));
        const auto started = Clock::now();
        init_renderer();
        log_.info(std::format("GUI renderer prepared in {:.3f} ms",
            std::chrono::duration<double, std::milli>(Clock::now() - started).count()));
    } catch (...) {
        release_device();
        throw;
    }
}

void FrameSession::init_renderer() {
    if (!imgui_) {
        IMGUI_CHECKVERSION();
        const ImGuiScope restore{ImGui::GetCurrentContext()};
        imgui_ = ImGui::CreateContext();
    }
    const ImGuiScope current{imgui_};
    if (!gui_initialized_) {
        gui_.init(fonts_, log_);
        gui_initialized_ = true;
    }
    // The caller's immediate context owns all resource creation and backend work.
    auto pass = std::make_unique<dx11::FrameGui>(*immediate_.Get(), log_, true);
    if (!ImGui_ImplDX11_Init(device_.Get(), immediate_.Get())) {
        throw std::runtime_error("Could not initialize ImGui on the game's D3D11 device");
    }
    backend_ready_ = true;
    if (!ImGui_ImplDX11_CreateDeviceObjects()) {
        throw std::runtime_error("Could not prepare ImGui device objects");
    }
    pass_ = std::move(pass);
}

void FrameSession::release_device() noexcept {
    if (imgui_) {
        auto* previous = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(imgui_);
        if (backend_ready_) ImGui_ImplDX11_Shutdown();
        if (previous == imgui_) previous = nullptr;
        ImGui::DestroyContext(imgui_);
        ImGui::SetCurrentContext(previous);
        imgui_ = nullptr;
        gui_initialized_ = backend_ready_ = false;
    }
    gui_.hide_immediately();
    gui_.set_frame_rate(features::FrameRateStatus::unavailable);
    pass_.reset();
    if (restore_multithread_) multithread_->SetMultithreadProtected(FALSE);
    restore_multithread_ = false;
    multithread_.Reset();
    immediate_.Reset();
    device_.Reset();
    width_ = height_ = 0;
    target_supported_ = true;
    presentation_.reset();
    format_ = DXGI_FORMAT_UNKNOWN;
    previous_frame_ = {};
    frames_ = blurred_ = 0;
    total_ms_ = max_ms_ = 0;
    single_threaded_device_ = false;
}

void FrameSession::render(IDXGISwapChain& chain, HWND window, WindowInput& input) {
    const auto menu = input.menu_session();
    if (!menu && !active() && target_supported_) return;
    const auto revision = input.geometry_revision();
    RECT client{};
    {
        const WindowCoordinates coordinates{window};
        if (!coordinates.valid() || IsIconic(window) || !GetClientRect(window, &client) ||
            client.right <= 0 || client.bottom <= 0) return;
    }

    const auto started = Clock::now();
    dx11::ComPtr<ID3D11Texture2D> buffer;
    check_hr(chain.GetBuffer(0, IID_PPV_ARGS(&buffer)), "Borrow the presented back buffer");
    D3D11_TEXTURE2D_DESC desc{};
    buffer->GetDesc(&desc);
    if (!uses_sdr_target(desc)) {
        if (target_supported_) {
            target_supported_ = false;
            input.set_target_available(false);
            close_output();
            log_.warn(std::format("GUI paused on unsupported D3D11 back buffer format={} samples={}",
                static_cast<unsigned>(desc.Format), desc.SampleDesc.Count));
        }
        return;
    }
    if (!target_supported_) {
        target_supported_ = true;
        input.set_target_available(true);
        log_.info("Compatible D3D11 back buffer restored");
        return; // A fresh shortcut and generation are required to open the GUI.
    }

    const gui::Extent buffer_size{static_cast<float>(desc.Width), static_cast<float>(desc.Height)};
    const gui::Extent client_size{static_cast<float>(client.right), static_cast<float>(client.bottom)};
    const bool inspect = !presentation_ || presentation_->revision != revision ||
        presentation_->geometry.buffer != buffer_size || presentation_->client != client_size;
    // Flip chains can change the source rectangle or rotation without resizing
    // the buffer or producing a window notification.
    const auto sampled = (inspect || presentation_->modern_chain)
        ? sample_output(chain, window, client, buffer_size) : std::nullopt;
    const auto output = sampled ? std::optional{sampled->geometry} :
        (!inspect && !presentation_->modern_chain ? std::optional{presentation_->geometry} : std::nullopt);
    const auto layout = output ? output->layout() : gui::Extent{};
    const float scale = gui::adaptive_scale(layout, gui_.settings().scale);
    if (scale == 0.0f) {
        if (input.close_for_geometry(revision, menu)) {
            log_.warn("GUI input released: could not establish a usable swap chain output");
        } else if (input.open()) {
            return; // A newer menu or geometry owns the next frame.
        }
        close_output();
        return;
    }

    const bool changed = !presentation_ || presentation_->geometry != *output;
    const bool reflow = changed || presentation_->scale != scale;
    const auto input_frame = imgui_input_.read(input, revision, reflow);
    if (input_frame.generation == 0) return; // Windows changed geometry during the sample.
    if (sampled && (inspect || changed)) {
        log_.info(std::format("GUI output pos={},{} size={}x{} client={}x{} buffer={}x{} dpi={} fullscreen={} effect={}",
            output->output.origin.x, output->output.origin.y,
            output->output.size.width, output->output.size.height, client.right, client.bottom, desc.Width, desc.Height,
            GetDpiForWindow(window), sampled->fullscreen, static_cast<unsigned>(sampled->swap_effect)));
    }
    presentation_ = Presentation{*output, client_size, input_frame.geometry, scale, sampled && sampled->modern_chain};
    const auto pixel_scale = output->framebuffer_scale();

    if (width_ != desc.Width || height_ != desc.Height || format_ != desc.Format) {
        pass_->target_resized();
        width_ = desc.Width;
        height_ = desc.Height;
        format_ = desc.Format;
        log_.info(std::format("Back buffer {}x{} format={}", width_, height_, static_cast<unsigned>(format_)));
    }
    dx11::ComPtr<ID3D11RenderTargetView> target;
    // Never keep the game's back buffer or a view between Present calls.
    check_hr(device_->CreateRenderTargetView(buffer.Get(), nullptr, &target), "Create a frame-scoped RTV");

    const ImGuiScope current{imgui_};
    auto& io = ImGui::GetIO();
    io.DisplaySize = {layout.width, layout.height};
    io.DisplayFramebufferScale = {pixel_scale.x, pixel_scale.y};
    io.DeltaTime = previous_frame_ == Clock::time_point{} ? 1.0f / 60.0f :
        std::clamp(std::chrono::duration<float>(started - previous_frame_).count(), 0.0001f, 0.1f);
    previous_frame_ = started;

    const auto validity = input_frame.validity();
    const ClipboardCommit clipboard{validity};
    imgui_input_.apply(input_frame, io, gui_, window, *output);
    const bool open = input.open();
    if (!open && gui_.visible()) queue_save();
    gui_.set_visible(open);
    gui_.set_frame_rate(frame_rate_.read(started));
    gui_.configure_adaptive(layout);
    if (multithread_ && !multithread_->GetMultithreadProtected()) {
        throw std::runtime_error("The game's immediate context is no longer protected");
    }
    ImGui_ImplDX11_NewFrame();
    if (!validity.valid()) imgui_input_.cancel(io, gui_);
    gui_.begin_frame(io.DeltaTime, false);
    if (!active()) {
        ImGui::EndFrame();
        input.wants_text(input_frame.generation, false);
        pass_->reset_surfaces();
        previous_frame_ = {};
        report_menu();
        return;
    }

    dx11::FrameGuiResult result;
    {
        // Serialize the whole D3D11 pass. The lock is released before Present.
        const ContextLock context_lock{multithread_.Get()};
        result = pass_->render(*target.Get(), gui_, true, &validity);
    }
    if (result == dx11::FrameGuiResult::skipped) {
        throw std::runtime_error("The current render target was rejected by FrameGui");
    }
    if (validity.valid()) {
        input.wants_text(input_frame.generation, open && io.WantTextInput);
        if (gui_.take_close_request()) input.request_close(window, input_frame.generation);
    } else imgui_input_.cancel(io, gui_);
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
    if (!frames_) log_.info(std::format("First GUI frame written on tid={} blur={} cpu_ms={:.3f}",
        GetCurrentThreadId(), result == dx11::FrameGuiResult::blurred, ms));
    ++frames_;
    if (result == dx11::FrameGuiResult::blurred) ++blurred_;
    total_ms_ += ms;
    max_ms_ = std::max(max_ms_, ms);
}

void FrameSession::close_output() {
    if (gui_.visible()) queue_save();
    gui_.hide_immediately();
    pass_->reset_surfaces();
    presentation_.reset();
    previous_frame_ = {};
    report_menu();
}

void FrameSession::report_menu() {
    if (!frames_) return;
    log_.info(std::format("Menu closed: frames={} blurred={} cpu_mean_ms={:.3f} cpu_max_ms={:.3f}",
        frames_, blurred_, total_ms_ / static_cast<double>(frames_), max_ms_));
    frames_ = blurred_ = 0;
    total_ms_ = max_ms_ = 0;
}

void FrameSession::queue_save() {
    if (!can_save_) return;
    const std::scoped_lock lock(save_mutex_);
    pending_save_ = gui_.settings();
    if (!save_queued_) save_queued_ = TrySubmitThreadpoolCallback(save_pending, this, nullptr) != FALSE;
}

void CALLBACK FrameSession::save_pending(PTP_CALLBACK_INSTANCE, void* context) noexcept {
    auto& self = *static_cast<FrameSession*>(context);
    for (;;) {
        std::optional<Settings> settings;
        {
            const std::scoped_lock lock(self.save_mutex_);
            settings = std::exchange(self.pending_save_, std::nullopt);
            if (!settings) {
                self.save_queued_ = false;
                return;
            }
        }
        try {
            if (save_settings(self.settings_path_, *settings)) continue;
        } catch (...) {
            // The pending copy has no resources that need cleanup on the render thread.
        }
        OutputDebugStringA("NFS2015Gui: Could not save internal GUI settings.\n");
    }
}

} // namespace nfs::game
