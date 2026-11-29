#include "overlay.hpp"

#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <format>
#include <stdexcept>

namespace nfs::overlay {
namespace {

constexpr wchar_t overlay_class[] = L"NFS2015ExternalOverlay";
constexpr int menu_hotkey = 1;
constexpr UINT_PTR refresh_timer = 1;
constexpr UINT refresh_open = 16, refresh_hidden = 75;

} // namespace

Overlay::Overlay(HINSTANCE instance, Target target, Settings settings, Log& log, OverlayOptions options)
    : instance_(instance), target_(std::move(target)), log_(log), options_(options), gui_(settings), input_(gui_) {
    gui_.hide_immediately();
}

Overlay::~Overlay() {
    if (window_) {
        hide(true);
        if (registered_) UnregisterHotKey(window_, menu_hotkey);
        KillTimer(window_, refresh_timer);
    }
    renderer_.reset();
    if (platform_ready_) {
        platform_ready_ = false;
        ImGui_ImplWin32_Shutdown();
    }
    if (context_) ImGui::DestroyContext(context_);
    if (window_) DestroyWindow(window_);
    if (class_) UnregisterClassW(overlay_class, instance_);
}

void Overlay::initialize(const std::filesystem::path& fonts) {
    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.lpfnWndProc = dispatch;
    type.hInstance = instance_;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = overlay_class;
    class_ = RegisterClassExW(&type);
    if (!class_) throw std::runtime_error("Could not register the separate overlay window.");
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP, overlay_class,
        L"NFS 2015 External Overlay", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance_, this);
    if (!window_) throw std::runtime_error("Could not create the separate overlay window.");
    IMGUI_CHECKVERSION();
    context_ = ImGui::CreateContext();
    gui_.init(fonts, log_);
    platform_ready_ = ImGui_ImplWin32_Init(window_);
    if (!platform_ready_) throw std::runtime_error("Could not initialize Win32 input for the overlay.");
    input_.ready(window_);
    BOOL effects = TRUE;
    reduced_motion_ = SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &effects, 0) && !effects;
    if (!SetTimer(window_, refresh_timer, refresh_hidden, nullptr)) {
        throw std::runtime_error("Could not start the overlay's window monitor.");
    }
}

void Overlay::run() {
    step();
    MSG msg{};
    while (!closed_) {
        const auto received = GetMessageW(&msg, nullptr, 0, 0);
        if (received == -1) throw std::runtime_error("Windows message dispatch failed.");
        if (received == 0) break;
        const bool refresh = msg.hwnd == window_ && (msg.message == WM_TIMER || msg.message == WM_HOTKEY);
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
        if (refresh && !closed_) step();
    }
}

void Overlay::set_hotkey(bool enable) {
    if (!enable) {
        if (registered_) {
            UnregisterHotKey(window_, menu_hotkey);
            registered_ = false;
        }
        hotkey_blocked_ = false;
        return;
    }
    if (registered_ || hotkey_blocked_) return;
    registered_ = RegisterHotKey(window_, menu_hotkey, MOD_NOREPEAT, static_cast<UINT>(gui_.settings().menu_key));
    if (!registered_) {
        hotkey_blocked_ = true;
        log_.warn(std::format("The overlay hotkey could not be registered (Win32 error {}).", GetLastError()));
    }
}

void Overlay::hide(bool return_focus) {
    if (!open_) return;
    open_ = false;
    gui_.hide_immediately();
    SendMessageW(window_, WM_CANCELMODE, 0, 0);
    if (return_focus && GetForegroundWindow() == window_) {
        if (const HWND game = target_.window(); game && measure_window(game)) {
            if (!SetForegroundWindow(game)) log_.info("Windows will determine the next foreground window.");
        }
    }
    ShowWindow(window_, SW_HIDE);
    if (renderer_) renderer_->stop_background();
    SetTimer(window_, refresh_timer, refresh_hidden, nullptr);
    owned_focus_ = false;
    opened_for_ = nullptr;
    log_.info("Overlay hidden. Capture and menu input released.");
}

void Overlay::place(const WindowGeometry& geometry) {
    if (EqualRect(&current_bounds_, &geometry.client)) return;
    const auto& area = geometry.client;
    if (!SetWindowPos(window_, HWND_TOPMOST, area.left, area.top, static_cast<int>(geometry.width()),
                      static_cast<int>(geometry.height()), SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        throw std::runtime_error("Could not align the overlay to the game's client area.");
    }
    current_bounds_ = area;
}

void Overlay::step(bool present) {
    if (closed_) return;
    if (hotkey_down_ && GetAsyncKeyState(gui_.settings().menu_key) >= 0) hotkey_down_ = false;
    if (!target_.alive()) {
        hide(false);
        set_hotkey(false);
        closed_ = true;
        log_.info("The target process exited. Closing the overlay.");
        return;
    }
    const HWND target = target_.window();
    const auto geometry = measure_window(target);
    HWND foreground = GetForegroundWindow();
    if (foreground == window_) owned_focus_ = true;
    if (open_ && (!geometry || target != opened_for_ ||
                  (foreground != window_ && (owned_focus_ || foreground != target)))) {
        hide(false);
        toggle_requested_ = false;
        foreground = GetForegroundWindow();
    }
    const bool in_scope = geometry && (foreground == target || foreground == window_);
    set_hotkey(in_scope);
    if (toggle_requested_) {
        toggle_requested_ = false;
        if (open_) {
            hide(true);
            return;
        }
        if (!in_scope || !registered_) return;
        place(*geometry);
        open_ = true;
        opened_for_ = target;
        gui_.set_visible(true);
        ShowWindow(window_, SW_SHOWNOACTIVATE);
        if (SetForegroundWindow(window_)) owned_focus_ = true;
        else log_.info("Windows deferred foreground access. Click the visible menu to focus it.");
        if (!SetTimer(window_, refresh_timer, refresh_open, nullptr)) {
            throw std::runtime_error("Could not start the overlay's frame timer.");
        }
        log_.info("Overlay shown over the target client area.");
    }
    if (!open_ || !geometry) return;
    place(*geometry);
    try {
        render(target, *geometry, present);
        ++frames_;
        if (gui_.take_close_request()) hide(true);
    } catch (const HResultError& error) {
        if (error.code() != DXGI_ERROR_DEVICE_RESET && error.code() != DXGI_ERROR_DEVICE_REMOVED) throw;
        const auto now = GetTickCount64();
        if (last_rebuild_ != 0 && now - last_rebuild_ < 2000) throw;
        last_rebuild_ = now;
        log_.warn("The overlay's D3D11 device was lost. Rebuilding the external renderer.");
        gui_.cancel_input();
        renderer_.reset();
    }
}

void Overlay::render(HWND target, const WindowGeometry& geometry, bool present) {
    if (!renderer_) renderer_ = std::make_unique<Renderer>(window_, geometry.width(), geometry.height(), log_, options_.debug);
    else renderer_->resize(geometry.width(), geometry.height());
    const auto& settings = gui_.settings();
    const float amount = options_.capture && settings.opacity < 100.0f ? settings.blur : 0.0f;
    const auto* blur = renderer_->background(target, geometry, amount);
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    auto& io = ImGui::GetIO();
    const auto dpi = GetDpiForWindow(window_);
    gui_.configure(io.DisplaySize, static_cast<float>(dpi ? dpi : 96u) / 96.0f);
    gui_.begin_frame(io.DeltaTime, reduced_motion_);
    gui_.draw(blur ? reinterpret_cast<ImTextureID>(blur) : ImTextureID_Invalid);
    ImGui::Render();
    renderer_->draw(*ImGui::GetDrawData(), present);
}

LRESULT CALLBACK Overlay::dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* self = reinterpret_cast<Overlay*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<Overlay*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return DefWindowProcW(window, message, wparam, lparam);
    }
    return self ? self->message(message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
}

LRESULT Overlay::message(UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_ERASEBKGND || message == WM_DPICHANGED) return 1;
    if (message == WM_TIMER) return 0;
    if (message == WM_CLOSE) {
        closed_ = true;
        return 0;
    }
    if (message == WM_HOTKEY && wparam == menu_hotkey) {
        if (registered_ && HIWORD(lparam) == gui_.settings().menu_key && !hotkey_down_) {
            hotkey_down_ = GetAsyncKeyState(gui_.settings().menu_key) < 0;
            toggle_requested_ = !toggle_requested_;
        }
        return 0;
    }
    if (message == WM_KEYUP && wparam == static_cast<WPARAM>(gui_.settings().menu_key)) hotkey_down_ = false;
    if (platform_ready_) {
        if (const auto result = input_.process(window_, message, wparam, lparam, false)) return *result;
    }
    return DefWindowProcW(window_, message, wparam, lparam);
}

} // namespace nfs::overlay
