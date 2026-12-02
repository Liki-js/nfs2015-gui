#include "frame_session.hpp"
#include "settings_storage.hpp"

#include "log.hpp"
#include "window_input.hpp"

#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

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
    format_ = DXGI_FORMAT_UNKNOWN;
    previous_frame_ = {};
    frames_ = blurred_ = 0;
    total_ms_ = max_ms_ = 0;
    single_threaded_device_ = false;
}

void FrameSession::render(IDXGISwapChain& chain, HWND window, WindowInput& input) {
    if (!input.open() && !active()) return;
    RECT client{};
    if (IsIconic(window) || !GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0) return;

    const auto started = Clock::now();
    dx11::ComPtr<ID3D11Texture2D> buffer;
    check_hr(chain.GetBuffer(0, IID_PPV_ARGS(&buffer)), "Borrow the presented back buffer");
    D3D11_TEXTURE2D_DESC desc{};
    buffer->GetDesc(&desc);
    if (!uses_sdr_target(desc)) {
        throw std::runtime_error(std::format("Unsupported D3D11 back buffer format={} samples={}",
            static_cast<unsigned>(desc.Format), desc.SampleDesc.Count));
    }

    if (width_ != desc.Width || height_ != desc.Height || format_ != desc.Format) {
        pass_->reset_surfaces();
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
    io.DisplaySize = {static_cast<float>(desc.Width), static_cast<float>(desc.Height)};
    io.DeltaTime = previous_frame_ == Clock::time_point{} ? 1.0f / 60.0f :
        std::clamp(std::chrono::duration<float>(started - previous_frame_).count(), 0.0001f, 0.1f);
    previous_frame_ = started;

    const auto input_frame = imgui_input_.read(input);
    const auto validity = input_frame.validity();
    const ClipboardCommit clipboard{validity};
    imgui_input_.apply(input_frame, io, gui_, window, client);
    const bool open = input.open();
    if (!open && gui_.visible()) queue_save();
    gui_.set_visible(open);
    gui_.set_frame_rate(frame_rate_.read(started));
    gui_.configure(io.DisplaySize, ImGui_ImplWin32_GetDpiScaleForHwnd(window));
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
