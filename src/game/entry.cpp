#include "log.hpp"
#include "frame_rate.hpp"
#include "frame_session.hpp"
#include "window_input.hpp"
#include "settings_storage.hpp"

#include <MinHook.h>

#include <atomic>
#include <cwchar>
#include <format>
#include <optional>
#include <string>

namespace nfs::game {
namespace {

using Present = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using FrameRateSession = features::PresentFrameRateSource::Session;

std::filesystem::path module_path(HMODULE module) {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) throw std::runtime_error("Could not identify the running module");
    path.resize(length);
    return path;
}

bool is_primary_window(HWND window) {
    DWORD process{};
    RECT client{};
    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId() &&
        IsWindowVisible(window) && !GetWindow(window, GW_OWNER) && GetAncestor(window, GA_ROOT) == window &&
        GetClientRect(window, &client) && client.right > 0 && client.bottom > 0;
}

class Runtime {
public:
    Runtime(const std::filesystem::path& assets, const std::filesystem::path& settings,
            const LoadSettingsResult& loaded, const std::filesystem::path& log)
        : log_(log), input_(loaded.settings.menu_key), frame_(log_, assets, settings, loaded, frame_rate_) {}

    [[nodiscard]] std::optional<FrameRateSession> before_present(IDXGISwapChain& chain) noexcept;
    void after_present(IDXGISwapChain& chain, HRESULT result, std::optional<FrameRateSession> session) noexcept;
    Log& log() { return log_; }

private:
    Log log_;
    WindowInput input_;
    features::PresentFrameRateSource frame_rate_source_;
    const features::FrameRate frame_rate_{frame_rate_source_};
    FrameSession frame_;
    std::mutex graphics_;
    IDXGISwapChain* chain_{};
    HWND window_{};
    DWORD thread_{};
    ULONGLONG last_present_{};
    ULONGLONG next_attach_{};
    ULONGLONG retry_at_{};
    ULONGLONG conflicting_present_{};
};

std::atomic<Runtime*> runtime{};
std::atomic<Present> original_present{};

std::optional<FrameRateSession> Runtime::before_present(IDXGISwapChain& chain) noexcept {
    try {
        const std::unique_lock lock(graphics_, std::try_to_lock);
        if (!lock) return std::nullopt;
        const DWORD thread = GetCurrentThreadId();
        const ULONGLONG now = GetTickCount64();
        const bool new_chain = &chain != chain_;
        const bool new_thread = thread_ && thread_ != thread;
        if (!new_chain && new_thread && now - last_present_ < 500) {
            if (!conflicting_present_) {
                input_.enable(false);
                frame_rate_source_.end_session();
                log_.warn(std::format("Present arrived on another thread (tid={}); GUI paused", thread));
            }
            conflicting_present_ = now;
            return std::nullopt;
        }
        if (new_chain || new_thread || retry_at_) {
            if (!new_chain && now < retry_at_) return std::nullopt;
            if (chain_ && IsWindow(window_) && now - last_present_ < 500) return std::nullopt;
            DXGI_SWAP_CHAIN_DESC desc{};
            if (FAILED(chain.GetDesc(&desc)) || !is_primary_window(desc.OutputWindow)) return std::nullopt;
            if (desc.SampleDesc.Count != 1 ||
                (desc.BufferDesc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
                 desc.BufferDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM)) return std::nullopt;

            if (new_thread && frame_.single_threaded_device()) return std::nullopt;
            frame_rate_source_.end_session();
            if (new_thread || desc.OutputWindow != window_) {
                input_.enable(false);
                frame_.release_device();
            }
            chain_ = &chain;
            window_ = desc.OutputWindow;
            thread_ = thread;
            last_present_ = now;
            next_attach_ = 0;
            retry_at_ = 0;
            conflicting_present_ = 0;
            try {
                frame_.bind(chain);
            } catch (const std::exception& error) {
                retry_at_ = now + 1000;
                input_.enable(false);
                log_.warn(error.what());
                return std::nullopt;
            }
            frame_rate_source_.begin_session();
            input_.enable(true);
            log_.info(std::format("Present chain={} render_tid={} window_tid={} {}x{} format={} effect={} buffers={}",
                static_cast<void*>(&chain), thread_, GetWindowThreadProcessId(window_, nullptr),
                desc.BufferDesc.Width, desc.BufferDesc.Height, static_cast<unsigned>(desc.BufferDesc.Format),
                static_cast<unsigned>(desc.SwapEffect), desc.BufferCount));
        }
        last_present_ = now;
        if (conflicting_present_) {
            if (now - conflicting_present_ < 500) return std::nullopt;
            input_.enable(true);
            conflicting_present_ = 0;
            frame_rate_source_.begin_session();
        }
        if (!input_.ready(window_)) {
            if (now >= next_attach_) {
                next_attach_ = now + 1000;
                if (!input_.attach(window_)) log_.warn("Could not attach to the game window's message thread");
            }
            return frame_rate_source_.session();
        }
        try {
            frame_.render(chain, window_, input_);
        } catch (const std::exception& error) {
            retry_at_ = now + 1000;
            input_.enable(false);
            frame_rate_source_.end_session();
            frame_.release_device();
            log_.warn(error.what());
            return std::nullopt;
        }
        return frame_rate_source_.session();
    } catch (...) {
        input_.enable(false);
        OutputDebugStringA("NFS2015Gui: could not process Present.\n");
        return std::nullopt;
    }
}

void Runtime::after_present(IDXGISwapChain& chain, HRESULT result, std::optional<FrameRateSession> session) noexcept {
    try {
        const std::unique_lock lock(graphics_, std::try_to_lock);
        if (!lock || &chain != chain_ || GetCurrentThreadId() != thread_ || retry_at_) return;
        if (result == S_OK) {
            if (session) frame_rate_source_.record(*session, features::FrameRateClock::now());
            return;
        }
        if (session) {
            const auto status = FAILED(result) ? features::FrameRateStatus::error : features::FrameRateStatus::unavailable;
            frame_rate_source_.interrupt(*session, status);
        }
        if (SUCCEEDED(result)) return;
        if (result != DXGI_ERROR_DEVICE_REMOVED && result != DXGI_ERROR_DEVICE_RESET && !frame_.device_removed()) return;
        input_.enable(false);
        frame_rate_source_.end_session();
        frame_.release_device();
        retry_at_ = GetTickCount64() + 1000;
        log_.warn(std::format("Present reported device loss (0x{:08X})", static_cast<unsigned long>(result)));
    } catch (...) {
        OutputDebugStringA("NFS2015Gui: could not process the Present result.\n");
    }
}

HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* chain, UINT sync_interval, UINT flags) noexcept {
    const auto original = original_present.load(std::memory_order_acquire);
    auto* plugin = runtime.load(std::memory_order_acquire);
    thread_local bool presenting = false;
    if (presenting || !plugin || !chain || (flags & (DXGI_PRESENT_TEST | DXGI_PRESENT_DO_NOT_WAIT))) {
        return original(chain, sync_interval, flags);
    }
    presenting = true;
    const auto session = plugin->before_present(*chain);
    const HRESULT result = original(chain, sync_interval, flags);
    if (session || FAILED(result)) plugin->after_present(*chain, result, session);
    presenting = false;
    return result;
}

struct ProbeWindow {
    HWND handle = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    ~ProbeWindow() { if (handle) DestroyWindow(handle); }
};

void* dxgi_present() {
    const ProbeWindow window;
    if (!window.handle) throw std::runtime_error("Could not create a hidden DXGI probe window");
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Width = desc.BufferDesc.Height = 16;
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 1;
    desc.OutputWindow = window.handle;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    dx11::ComPtr<IDXGISwapChain> probe;
    check_hr(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
        nullptr, 0, D3D11_SDK_VERSION, &desc, &probe, nullptr, nullptr, nullptr),
        "Create a temporary DXGI swap chain for Present discovery");

    // IDXGISwapChain's first method follows the eight inherited COM methods.
    constexpr std::size_t present_slot = 8;
    void* address = (*reinterpret_cast<void***>(probe.Get()))[present_slot];
    HMODULE owner{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(address), &owner) || owner != GetModuleHandleW(L"dxgi.dll")) {
        throw std::runtime_error("The probe's Present entry does not belong to DXGI");
    }
    return address;
}

void check_hook(MH_STATUS status, const char* operation) {
    if (status != MH_OK) throw std::runtime_error(std::format("{}: {}", operation, MH_StatusToString(status)));
}

void install_present(std::unique_ptr<Runtime> plugin) {
    void* target = dxgi_present();
    check_hook(MH_Initialize(), "Initialize MinHook");
    try {
        void* original{};
        check_hook(MH_CreateHook(target, reinterpret_cast<void*>(present), &original), "Prepare DXGI Present");
        original_present.store(reinterpret_cast<Present>(original), std::memory_order_release);
        runtime.store(plugin.get(), std::memory_order_release);
        check_hook(MH_EnableHook(target), "Activate DXGI Present");
        (void)plugin.release();
        // Hook callbacks and the window subclass are process-lifetime code.
        OutputDebugStringA("NFS2015Gui: DXGI Present is active.\n");
    } catch (...) {
        runtime.store(nullptr, std::memory_order_release);
        MH_Uninitialize();
        throw;
    }
}

void initialize() {
    if (_wcsicmp(module_path(nullptr).filename().c_str(), L"NFS16.exe") != 0) return;
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&initialize), &module)) {
        throw std::runtime_error("Could not retain the ASI for the process lifetime");
    }
    const auto directory = default_settings_directory();
    const auto settings = directory / "internal.ini";
    const auto log_path = directory / std::format("internal-{}.log", GetCurrentProcessId());
    const auto fonts = module_path(module).parent_path() / "NFS2015Gui" / "fonts";
    auto plugin = std::make_unique<Runtime>(fonts, settings, load_settings(settings), log_path);
    plugin->log().info(std::format("InitializeASI pid={} tid={} version={}",
        GetCurrentProcessId(), GetCurrentThreadId(), NFS_GUI_VERSION));
    try {
        install_present(std::move(plugin));
    } catch (const std::exception& error) {
        // Installation failed before any GUI calls were made. Keep the diagnostic.
        OutputDebugStringA(error.what());
        std::ofstream failure(log_path, std::ios::app);
        failure << "Present setup failed: " << error.what() << '\n';
    }
}

} // namespace
} // namespace nfs::game

extern "C" __declspec(dllexport) void InitializeASI() noexcept {
    static std::once_flag initialized;
    try {
        std::call_once(initialized, nfs::game::initialize);
    } catch (const std::exception& error) {
        OutputDebugStringA(error.what());
    } catch (...) {
        OutputDebugStringA("NFS2015Gui: initialization failed.\n");
    }
}
