#include "host.hpp"

#include "settings_storage.hpp"

#include <Shellapi.h>
#include <dwmapi.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <vector>
#ifdef _DEBUG
#include <crtdbg.h>
#endif

namespace nfs::host {
namespace {

constexpr wchar_t class_name[] = L"NFS2015Stage01GuiHost";
constexpr DWORD window_style = WS_OVERLAPPEDWINDOW;
constexpr DWORD window_ex_style = WS_EX_APPWINDOW;

bool prefers_less_motion() {
    BOOL enabled = TRUE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && !enabled;
}

std::filesystem::path executable_directory() {
    std::vector<wchar_t> buffer(32768);
    const DWORD used = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (used == 0 || used == buffer.size()) throw std::runtime_error("Could not locate bundled assets");
    return std::filesystem::path(std::wstring_view(buffer.data(), used)).parent_path();
}

std::wstring wide(const char* text) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (length <= 1) return L"The host could not start.";
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), length);
    result.pop_back();
    return result;
}

struct ComApartment {
    ComApartment() { check_hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED), "Initialize COM"); }
    ~ComApartment() { CoUninitialize(); }
};

struct LaunchOptions {
    RendererOptions renderer;
    std::filesystem::path evidence;
    std::filesystem::path capture_log;
    std::filesystem::path measurement;
    VerificationOptions verification;
    TestScene scene{TestScene::night};
    unsigned benchmark_frames{}, recovery_seconds{};
    unsigned benchmark_width{1280}, benchmark_height{800};
    bool reset_settings{}, capture_closed{}, scaling{}, blur_verification{}, pass_timings{};
};

unsigned measurement_count(std::wstring_view value, unsigned minimum, unsigned maximum, const char* option) {
    unsigned parsed = 0;
    for (const wchar_t digit : value) {
        if (digit < L'0' || digit > L'9') {
            throw std::runtime_error(std::format("{} requires a whole number", option));
        }
        parsed = parsed * 10 + static_cast<unsigned>(digit - L'0');
        if (parsed > maximum) break;
    }
    if (parsed < minimum || parsed > maximum) {
        throw std::runtime_error(std::format("{} requires a value in {}–{}", option, minimum, maximum));
    }
    return parsed;
}

LaunchOptions arguments() {
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> args(
        CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!args) throw std::runtime_error("Could not read command-line arguments");
    LaunchOptions options;
#ifdef _DEBUG
    options.renderer.debug = true;
#endif
    for (int index = 1; index < count; ++index) {
        const std::wstring_view arg(args.get()[index]);
        if ((arg == L"--verify" || arg == L"--verify-scaling" || arg == L"--verify-blur") && index + 1 < count) {
            if (!options.evidence.empty()) throw std::runtime_error("Run one verification at a time");
            options.evidence = args.get()[++index];
            options.scaling = arg == L"--verify-scaling";
            options.blur_verification = arg == L"--verify-blur";
        }
        else if (arg == L"--capframex" && index + 2 < count) {
            options.capture_log = args.get()[++index];
            const std::wstring_view profile(args.get()[++index]);
            if (options.capture_log.empty() || (profile != L"closed" && profile != L"material" && profile != L"blur")) {
                throw std::runtime_error("--capframex requires a directory and a closed, material or blur profile");
            }
            options.capture_closed = profile == L"closed";
            options.renderer.disable_blur = profile == L"material";
            options.renderer.immediate_present = true;
        }
        else if (arg == L"--soak" && index + 1 < count) {
            const std::wstring seconds = args.get()[++index];
            std::size_t used = 0;
            const auto parsed = std::stoul(seconds, &used);
            if (used != seconds.size() || parsed < 1 || parsed > 90) {
                throw std::runtime_error("--soak requires 1–90 seconds");
            }
            options.verification.soak_seconds = parsed;
        }
        else if ((arg == L"--benchmark" || arg == L"--benchmark-passes" || arg == L"--recovery-soak") && index + 2 < count) {
            if (!options.measurement.empty()) throw std::runtime_error("Run one measurement at a time");
            options.measurement = args.get()[++index];
            const std::wstring_view quantity(args.get()[++index]);
            if (options.measurement.empty()) throw std::runtime_error("Provide a measurement output directory");
            if (arg != L"--recovery-soak") {
                options.pass_timings = arg == L"--benchmark-passes";
                options.benchmark_frames = measurement_count(quantity, 1, 3000, "--benchmark");
                if (index + 2 < count && !std::wstring_view(args.get()[index + 1]).starts_with(L"--")) {
                    options.benchmark_width = measurement_count(args.get()[++index], 435, 8192, "--benchmark width");
                    options.benchmark_height = measurement_count(args.get()[++index], 320, 8192, "--benchmark height");
                }
            } else options.recovery_seconds = measurement_count(quantity, 5, 1800, "--recovery-soak");
        }
        else if (arg == L"--record") options.verification.record = true;
        else if (arg == L"--contrast") options.scene = TestScene::contrast;
        else if (arg == L"--warp") options.renderer.warp = true;
        else if (arg == L"--no-blur") options.renderer.disable_blur = true;
        else if (arg == L"--reset-settings") options.reset_settings = true;
        else throw std::runtime_error("Use --warp, --no-blur, --contrast, --reset-settings, --verify <directory> "
                                      "[--record] [--soak <seconds>], --verify-scaling <directory>, --verify-blur <directory>, "
                                      "--capframex <directory> <closed|material|blur>, "
                                      "--benchmark [or --benchmark-passes] <directory> <frames> [width height] "
                                      "or --recovery-soak <directory> <seconds>");
    }
    if (!options.evidence.empty() && !options.capture_log.empty()) {
        throw std::runtime_error("--capframex and --verify are separate runs");
    }
    options.verification.fallback = options.renderer.disable_blur;
    if (options.verification.fallback && (options.verification.record || options.verification.soak_seconds != 0)) {
        throw std::runtime_error("Long verification options require the live blur path");
    }
    if (options.evidence.empty() && (options.verification.record || options.verification.soak_seconds != 0)) {
        throw std::runtime_error("--record and --soak require --verify");
    }
    if ((options.scaling || options.blur_verification) &&
        (options.verification.record || options.verification.soak_seconds != 0 || options.verification.fallback)) {
        throw std::runtime_error("Use --verify-scaling and --verify-blur with the default graphics workload");
    }
    if (!options.measurement.empty() && (!options.evidence.empty() || !options.capture_log.empty() ||
        options.renderer.disable_blur || options.reset_settings || options.scene != TestScene::night)) {
        throw std::runtime_error("Measurements use an isolated workload with the live blur path");
    }
    if (!options.evidence.empty() || options.recovery_seconds != 0) options.renderer.debug = true;
    return options;
}

void measure(Host& host, const LaunchOptions& options, const std::filesystem::path& output) {
    const bool timing = options.benchmark_frames != 0;
    std::ofstream report(output / (timing ? "benchmark.txt" : "recovery-soak.txt"), std::ios::trunc);
    if (!report) throw std::runtime_error("Could not open measurement report");
    const char* diagnostics = host.renderer().debug_layer() ? "enabled" :
                              options.renderer.debug ? "unavailable" : "disabled";
    report << "Build " << NFS_GUI_VERSION << ", adapter " << host.renderer().adapter()
           << ", D3D11 debug layer " << diagnostics << '\n';
    SendMessageW(host.window(), WM_SETFOCUS, 0, 0);
    if (timing) {
        host.set_client_size(options.benchmark_width, options.benchmark_height);
        host.frame(5.0f, 1.0f / 60.0f);
        if (host.renderer().width() != options.benchmark_width || host.renderer().height() != options.benchmark_height) {
            throw std::runtime_error("Benchmark swap chain size differs from the requested size");
        }
        std::ofstream samples(output / "frames.csv", std::ios::trunc);
        if (!samples) throw std::runtime_error("Could not open benchmark samples");
        std::ofstream passes;
        if (options.pass_timings) {
            passes.open(output / "passes.csv", std::ios::trunc);
            if (!passes) throw std::runtime_error("Could not open pass samples");
        }
        benchmark(host, report, options.benchmark_frames, &samples, options.pass_timings ? &passes : nullptr);
        samples.flush();
        if (!samples) throw std::runtime_error("Could not write benchmark samples");
        if (options.pass_timings && !passes.flush()) throw std::runtime_error("Could not write pass samples");
    } else {
        soak(host, options.recovery_seconds, report, std::clamp(options.recovery_seconds / 20, 1u, 30u));
    }
    if (host.renderer().debug_issues() != 0) throw std::runtime_error("D3D11 reported warnings during the measurement");
    report.flush();
    if (!report) throw std::runtime_error("Could not write measurement report");
}

} // namespace

Host::Host(HINSTANCE instance, Settings settings, RendererOptions options, Log& log,
           const features::FrameRateSource* source)
    : instance_(instance), log_(log), options_(options), frame_rate_(source ? *source : frame_rate_source_),
      gui_(settings), input_(gui_) {}

Host::~Host() {
    if (window_ && GetCapture() == window_) ReleaseCapture();
    release_graphics();
    release_context();
    if (window_) DestroyWindow(window_);
    if (window_class_) UnregisterClassW(class_name, instance_);
}

void Host::initialize(const std::filesystem::path& assets, bool verification) {
    verification_ = verification;
    reduced_motion_ = !verification && prefers_less_motion();
    WNDCLASSEXW info{};
    info.cbSize = sizeof(info);
    info.style = CS_DBLCLKS;
    info.lpfnWndProc = dispatch;
    info.hInstance = instance_;
    info.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    info.lpszClassName = class_name;
    window_class_ = RegisterClassExW(&info);
    if (!window_class_) throw std::runtime_error("RegisterClassExW failed");

    RECT area{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0)) {
        area = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    const auto work_width = static_cast<int>(area.right - area.left);
    const auto work_height = static_cast<int>(area.bottom - area.top);
    const int width = verification ? 1280 : std::clamp(work_width - 80, 420, 1320);
    const int height = verification ? 800 : std::clamp(work_height - 75, 330, 860);
    window_ = CreateWindowExW(window_ex_style, class_name, L"NFS 2015 \u00b7 GUI Test Host", window_style,
        area.left + std::max(0, (work_width - width) / 2),
        area.top + std::max(0, (work_height - height) / 2),
        width, height, nullptr, nullptr, instance_, this);
    if (!window_) throw std::runtime_error("CreateWindowExW failed");
    const BOOL dark = TRUE;
    if (FAILED(DwmSetWindowAttribute(window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark)))) {
        log_.info("Using the system title-bar theme");
    }
    if (verification) set_client_size(1280, 800);
    RECT client{};
    GetClientRect(window_, &client);
    queued_width_ = static_cast<unsigned>(client.right), queued_height_ = static_cast<unsigned>(client.bottom);

    fonts_ = assets / "fonts";
    init_context();
    init_graphics(queued_width_, queued_height_);
    input_.ready(window_);
    log_.info(std::format("ImGui {} initialized; window DPI {}; Win32 input ready",
                          IMGUI_VERSION, GetDpiForWindow(window_)));
}

void Host::init_context() {
    IMGUI_CHECKVERSION();
    context_ = ImGui::CreateContext();
    gui_.init(fonts_, log_);
    platform_ready_ = ImGui_ImplWin32_Init(window_);
    if (!platform_ready_) throw std::runtime_error("ImGui Win32 backend initialization failed");
}

void Host::release_context() {
    if (platform_ready_) {
        platform_ready_ = false;
        ImGui_ImplWin32_Shutdown();
    }
    if (context_) {
        ImGui::DestroyContext(context_);
        context_ = nullptr;
    }
}

void Host::init_graphics(unsigned width, unsigned height) {
    renderer_ = std::make_unique<Renderer>(window_, width, height, options_, log_);
    render_ready_ = ImGui_ImplDX11_Init(&renderer_->device(), &renderer_->context());
    if (!render_ready_) throw std::runtime_error("ImGui DX11 backend initialization failed");
    if (!minimized_) frame_rate_source_.begin_session();
}

void Host::release_graphics() {
    frame_rate_source_.end_session();
    gui_.set_frame_rate(features::FrameRateStatus::unavailable);
    if (render_ready_) {
        ImGui_ImplDX11_Shutdown();
        render_ready_ = false;
    }
    renderer_.reset();
}

void Host::recreate_graphics(bool recreate_context) {
    const unsigned width = renderer_->width(), height = renderer_->height();
    if (recreate_context) SendMessageW(window_, WM_CANCELMODE, 0, 0);
    else gui_.cancel_input();
    dx11::ComPtr<ID3D11Device> retired;
    if (verification_ && renderer_->debug_layer()) retired = &renderer_->device();
    release_graphics();
    if (recreate_context) release_context();
    retired_device_objects_ = retired ? live_graphics_objects(*retired.Get()) : std::nullopt;
    retired.Reset();
    if (recreate_context) init_context();
    init_graphics(width, height);
    log_.info(recreate_context ? "Recreated DX11 device and ImGui context; retained GUI state" :
                                "Recreated DX11 device and ImGui renderer; retained GUI state");
}

void Host::recover_loss(HRESULT result) {
    const HRESULT reason = renderer_->device().GetDeviceRemovedReason();
    log_.warn(std::format("DX11 device lost (0x{:08X}, reason 0x{:08X})",
                         static_cast<unsigned long>(result), static_cast<unsigned long>(reason)));
    recreate_graphics();
}

void Host::frame(float scene_time, float fixed_seconds, bool effects, const dx11::FrameDiagnostics* diagnostics) {
    if (minimized_) return;
    if (queued_width_ != 0 && queued_height_ != 0) {
        auto result = renderer_->resize(queued_width_, queued_height_);
        if (device_lost(result)) {
            recover_loss(result);
            result = renderer_->resize(queued_width_, queued_height_);
        }
        check_hr(result, "Resize the DXGI swap chain");
    }
    if (gui_.visible() || gui_.visibility() > 0.0f) {
        gui_.set_frame_rate(frame_rate_.read(features::FrameRateClock::now()));
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    auto& io = ImGui::GetIO();
    const gui::Extent geometry{static_cast<float>(renderer_->width()), static_cast<float>(renderer_->height())};
    io.DisplaySize = {geometry.width, geometry.height};
    if (fixed_seconds > 0) io.DeltaTime = fixed_seconds;
    gui_.configure_adaptive(geometry);
    gui_.begin_frame(io.DeltaTime, reduced_motion_);
    renderer_->draw_scene(scene_time, scene_);
    const auto rendered = renderer_->draw_gui(gui_, effects, diagnostics);
    if (gui_.take_close_request()) input_.close(window_);
    if (verification_) {
        const bool blur = rendered == dx11::FrameGuiResult::blurred;
        frame_statistics_ = {blur ? 4u : 1u, 0u, blur ? 1u : 0u};
        if (rendered == dx11::FrameGuiResult::skipped) return;
        for (const auto* commands : ImGui::GetDrawData()->CmdLists) {
            for (const auto& batch : commands->CmdBuffer) {
                if (!batch.UserCallback && batch.ElemCount != 0 &&
                    batch.ClipRect.x < batch.ClipRect.z && batch.ClipRect.y < batch.ClipRect.w) {
                    ++frame_statistics_.gui_draws;
                }
            }
        }
    }
}

void Host::run(int show_command) {
    using Clock = std::chrono::steady_clock;
    const auto started = Clock::now();
    ShowWindow(window_, show_command);
    bool occluded = false;
    while (!closed_) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                closed_ = true;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (closed_) break;
        if (display_change_) {
            display_change_ = false;
            toggle_display_mode();
        }
        if (minimized_ || occluded) {
            if (!minimized_) {
                const auto status = renderer_->present(true);
                if (device_lost(status)) {
                    recover_loss(status);
                    occluded = false;
                } else {
                    check_hr(status, "Test DXGI visibility");
                    occluded = status == DXGI_STATUS_OCCLUDED;
                }
            }
            if (minimized_ || occluded) {
                MsgWaitForMultipleObjectsEx(0, nullptr, 100, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                continue;
            }
        }
        const float seconds = std::chrono::duration<float>(Clock::now() - started).count();
        frame(seconds);
        const auto session = frame_rate_source_.session();
        const HRESULT result = renderer_->present();
        if (session) {
            if (result == S_OK) {
                frame_rate_source_.record(*session, Clock::now());
            } else {
                const auto status = FAILED(result) ? features::FrameRateStatus::error : features::FrameRateStatus::unavailable;
                frame_rate_source_.interrupt(*session, status);
            }
        }
        if (device_lost(result)) recover_loss(result);
        else check_hr(result, "Present the host frame");
        occluded = result == DXGI_STATUS_OCCLUDED;
    }
    if (renderer_->debug_issues() != 0) log_.warn("D3D11 debug diagnostics were recorded");
}

void Host::set_client_size(unsigned width, unsigned height) {
    RECT rect{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    const auto style = static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE));
    const auto ex_style = static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(&rect, style, FALSE, ex_style, GetDpiForWindow(window_)) ||
        !SetWindowPos(window_, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                      SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER)) {
        throw std::runtime_error("Set client size failed");
    }
    RECT actual{};
    GetClientRect(window_, &actual);
    queued_width_ = static_cast<unsigned>(actual.right);
    queued_height_ = static_cast<unsigned>(actual.bottom);
}

void Host::toggle_display_mode() {
    if (!fullscreen_) {
        placement_.length = sizeof(placement_);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetWindowPlacement(window_, &placement_) ||
            !GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor)) {
            throw std::runtime_error("Could not enter borderless mode");
        }
        if (!IsWindowVisible(window_)) placement_.showCmd = SW_HIDE;
        SetWindowLongPtrW(window_, GWL_STYLE, GetWindowLongPtrW(window_, GWL_STYLE) & ~static_cast<LONG_PTR>(window_style));
        const auto& rect = monitor.rcMonitor;
        if (!SetWindowPos(window_, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                          SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED)) {
            throw std::runtime_error("Could not size borderless window");
        }
    } else {
        SetWindowLongPtrW(window_, GWL_STYLE, GetWindowLongPtrW(window_, GWL_STYLE) | window_style);
        if (!SetWindowPlacement(window_, &placement_) ||
            !SetWindowPos(window_, nullptr, 0, 0, 0, 0,
                          SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED)) {
            throw std::runtime_error("Could not restore the windowed mode");
        }
    }
    fullscreen_ = !fullscreen_;
}

LRESULT CALLBACK Host::dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* host = reinterpret_cast<Host*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        host = static_cast<Host*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        host->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(host));
    }
    if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return DefWindowProcW(window, message, wparam, lparam);
    }
    return host ? host->message(message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
}

LRESULT Host::message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_SIZE) {
        const auto width = static_cast<unsigned>(LOWORD(lparam));
        const auto height = static_cast<unsigned>(HIWORD(lparam));
        if (platform_ready_ && (width != queued_width_ || height != queued_height_)) {
            input_.process(window_, WM_CANCELMODE, 0, 0);
        }
        minimized_ = wparam == SIZE_MINIMIZED;
        if (minimized_) {
            frame_rate_source_.end_session();
        } else {
            if (render_ready_ && !frame_rate_source_.session()) frame_rate_source_.begin_session();
            queued_width_ = width;
            queued_height_ = height;
        }
        return 0;
    }
    if (message == WM_GETMINMAXINFO) {
        auto& info = *reinterpret_cast<MINMAXINFO*>(lparam);
        if (verification_) {
            // The hidden swap-chain tests may use sizes larger than the physical monitor.
            info.ptMaxTrackSize = {8192, 8192};
        } else {
            info.ptMinTrackSize = {435, 320};
        }
        return 0;
    }
    if (message == WM_DPICHANGED) {
        if (platform_ready_) input_.process(window_, WM_CANCELMODE, 0, 0);
        if (!fullscreen_ && lparam != 0) {
            const auto& bounds = *reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    if (message == WM_SETTINGCHANGE && !verification_) reduced_motion_ = prefers_less_motion();
    if (message == WM_SYSKEYDOWN && wparam == VK_RETURN && (lparam & (1L << 29)) != 0) {
        if ((lparam & (1L << 30)) == 0) display_change_ = !display_change_;
        return 0;
    }
    if (message == WM_CLOSE) {
        closed_ = true;
        return 0;
    }
    if (message == WM_ERASEBKGND) return 1;
    if (platform_ready_) {
        if (const auto result = input_.process(window_, message, wparam, lparam)) return *result;
    }
    return DefWindowProcW(window_, message, wparam, lparam);
}

} // namespace nfs::host

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR command_line, _In_ int show_command) {
    using namespace nfs;
    using namespace nfs::host;
    const std::wstring_view command(command_line);
    const bool expects_report = command.contains(L"--verify") || command.contains(L"--capframex") ||
                                command.contains(L"--benchmark") || command.contains(L"--recovery-soak");
#ifdef _DEBUG
    if (expects_report) {
        _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    }
#endif
    try {
        ImGui_ImplWin32_EnableDpiAwareness();
        ComApartment apartment;
        const auto options = arguments();
        const bool verifying = !options.evidence.empty();
        const bool capturing = !options.capture_log.empty();
        const bool measuring = !options.measurement.empty();
        const auto directory = verifying ? std::filesystem::absolute(options.evidence) :
                               measuring ? std::filesystem::absolute(options.measurement) :
                               capturing ? std::filesystem::absolute(options.capture_log) : default_settings_directory();
        const auto settings_file = directory / L"settings.ini";
        const auto loaded = verifying || measuring || capturing || options.reset_settings
                            ? LoadSettingsResult{} : load_settings(settings_file);
        Log log(directory / L"host.log");
        log.info(std::format("NFS 2015 GUI Test Host {} starting", NFS_GUI_VERSION));
        if (loaded.status == SettingsStatus::repaired) log.warn("Ignored invalid settings fields");
        const bool can_save = loaded.status != SettingsStatus::unsupported && loaded.status != SettingsStatus::unreadable;
        if (!can_save) log.warn("Using defaults and preserving the unsupported or unreadable settings file");
        {
            FrameRateFixture fixture_frames;
            Host host(instance, loaded.settings, options.renderer, log, verifying || measuring ? &fixture_frames : nullptr);
            host.initialize(executable_directory() / L"assets", verifying || measuring);
            if (options.scaling) {
                verify_scaling(host, directory);
            } else if (options.blur_verification) {
                verify_blur(host, directory);
            } else if (verifying) {
                verify(host, directory, log, options.verification, fixture_frames);
            } else if (measuring) {
                measure(host, options, directory);
            } else {
                if (capturing) {
                    host.set_client_size(1280, 800);
                    host.ui().set_visible(!options.capture_closed);
                }
                host.set_scene(options.scene);
                host.run(capturing ? SW_SHOWNOACTIVATE : show_command);
                if (!capturing && can_save && !save_settings(settings_file, host.ui().settings())) {
                    log.warn("Could not save settings; the previous file was preserved");
                }
            }
        }
        log.info("Host shutdown complete");
        return 0;
    } catch (const std::exception& error) {
        OutputDebugStringA(error.what());
        if (expects_report) std::fprintf(stderr, "GUI Test Host failed: %s\n", error.what());
        try {
            const auto options = arguments();
            if (!options.evidence.empty()) {
                std::ofstream file(options.evidence / "verification.txt", std::ios::app);
                file << "FAIL " << error.what() << '\n';
            } else if (!options.measurement.empty()) {
                std::ofstream file(options.measurement / (options.benchmark_frames ? "benchmark.txt" : "recovery-soak.txt"),
                                   std::ios::app);
                file << "FAIL " << error.what() << '\n';
            } else if (!options.capture_log.empty()) {
                Log log(options.capture_log / "last-error.log");
                log.warn(error.what());
            } else {
                Log log(default_settings_directory() / "last-error.log");
                log.warn(error.what());
            }
        } catch (...) {
            // Startup diagnostics may be unavailable before an output directory exists.
        }
        if (!expects_report) MessageBoxW(nullptr, wide(error.what()).c_str(), L"NFS 2015 GUI Test Host", MB_ICONERROR);
        return 1;
    }
}
