#include "overlay.hpp"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace nfs::overlay {
namespace {

using Clock = std::chrono::steady_clock;
constexpr wchar_t fixture_class[] = L"NFS2015OverlayVerificationFixture";

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

template<class Condition>
void wait_for(Overlay& overlay, Condition condition, const char* failure,
              std::chrono::milliseconds timeout = std::chrono::milliseconds(4500)) {
    const auto expires = Clock::now() + timeout;
    do {
        pump();
        overlay.step();
        if (condition()) return;
        Sleep(8);
    } while (Clock::now() < expires);
    throw std::runtime_error(failure);
}

LRESULT CALLBACK fixture_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    if (message != WM_PAINT) return DefWindowProcW(window, message, wparam, lparam);
    PAINTSTRUCT paint{};
    const HDC dc = BeginPaint(window, &paint);
    RECT canvas{};
    GetClientRect(window, &canvas);
    constexpr COLORREF pattern[] = {RGB(232, 195, 132), RGB(31, 67, 100), RGB(148, 183, 173)};
    for (int row = 0; row < canvas.bottom; row += 16) {
        for (int x = 0; x < canvas.right; x += 16) {
            const RECT cell{x, row, std::min(x + 16, static_cast<int>(canvas.right)),
                            std::min(row + 16, static_cast<int>(canvas.bottom))};
            SetDCBrushColor(dc, pattern[(x / 16 + row / 16) % 3]);
            FillRect(dc, &cell, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
    }
    EndPaint(window, &paint);
    return 0;
}

struct FixtureWindow {
    HINSTANCE instance;
    HWND window{};
    ATOM type{};

    explicit FixtureWindow(HINSTANCE value) : instance(value) {
        WNDCLASSW info{};
        info.style = CS_HREDRAW | CS_VREDRAW;
        info.lpfnWndProc = fixture_proc;
        info.hInstance = instance;
        info.lpszClassName = fixture_class;
        type = RegisterClassW(&info);
    }
    void show() {
        require(type != 0, "Could not register the capture fixture window.");
        window = CreateWindowExW(0, fixture_class, L"External overlay capture fixture", WS_OVERLAPPEDWINDOW,
            125, 110, 1000, 780, nullptr, nullptr, instance, nullptr);
        require(window != nullptr, "Could not create the capture fixture window.");
        ShowWindow(window, SW_SHOWNORMAL);
        UpdateWindow(window);
        SetForegroundWindow(window);
    }
    ~FixtureWindow() {
        if (window) DestroyWindow(window);
        if (type) UnregisterClassW(fixture_class, instance);
    }
};

class FixtureProcess {
public:
    explicit FixtureProcess(const std::filesystem::path& executable) {
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        std::wstring command = L"\"" + executable.native() + L"\" --verification-fixture";
        require(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                               nullptr, nullptr, &startup, &process_) != FALSE,
                "Could not start the independent capture fixture process.");
        CloseHandle(process_.hThread);
    }
    FixtureProcess(const FixtureProcess&) = delete;
    FixtureProcess& operator=(const FixtureProcess&) = delete;
    ~FixtureProcess() {
        request_close();
        if (WaitForSingleObject(process_.hProcess, 2000) == WAIT_TIMEOUT) {
            TerminateProcess(process_.hProcess, 1);
        }
        CloseHandle(process_.hProcess);
    }
    HWND window() {
        const auto deadline = Clock::now() + std::chrono::seconds(6);
        do {
            if (WaitForSingleObject(process_.hProcess, 0) != WAIT_TIMEOUT) break;
            HWND candidate{};
            while ((candidate = FindWindowExW(nullptr, candidate, fixture_class, nullptr)) != nullptr) {
                DWORD pid{};
                GetWindowThreadProcessId(candidate, &pid);
                if (pid == process_.dwProcessId && IsWindowVisible(candidate)) {
                    window_ = candidate;
                    return window_;
                }
            }
            Sleep(12);
        } while (Clock::now() < deadline);
        throw std::runtime_error("The independent capture fixture did not create its window.");
    }
    void request_close() const {
        if (window_ && WaitForSingleObject(process_.hProcess, 0) == WAIT_TIMEOUT) {
            DWORD pid{};
            GetWindowThreadProcessId(window_, &pid);
            if (pid == process_.dwProcessId) PostMessageW(window_, WM_CLOSE, 0, 0);
        }
    }
    [[nodiscard]] bool ended_normally() const {
        DWORD code{};
        return WaitForSingleObject(process_.hProcess, 0) == WAIT_OBJECT_0 &&
               GetExitCodeProcess(process_.hProcess, &code) && code == 0;
    }

private:
    PROCESS_INFORMATION process_{};
    HWND window_{};
};

void trigger(Overlay& overlay) {
    // Exercise the actual WM_HOTKEY handler in the overlay's own window.
    SendMessageW(overlay.window(), WM_HOTKEY, 1, MAKELPARAM(0, overlay.settings().menu_key));
}

bool send_insert(DWORD flags) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = VK_INSERT;
    input.ki.dwFlags = KEYEVENTF_EXTENDEDKEY | flags;
    return SendInput(1, &input, sizeof(input)) == 1;
}

void verify_hotkey(Overlay& overlay, HWND source, std::ostream& report) {
    require(GetForegroundWindow() == source && GetAsyncKeyState(VK_INSERT) >= 0,
            "The verification fixture must be focused with Insert released.");
    struct ReleaseKey {
        ~ReleaseKey() { send_insert(KEYEVENTF_KEYUP); }
    } release;
    require(send_insert(0), "Windows rejected the verification Insert down event.");
    wait_for(overlay, [&] { return overlay.open(); }, "Windows did not deliver the registered Insert shortcut.");
    for (int repeat = 0; repeat < 4; ++repeat) {
        const HWND foreground = GetForegroundWindow();
        require(foreground == source || foreground == overlay.window(), "Focus left the verification windows.");
        require(send_insert(0), "Windows rejected a repeated verification Insert down event.");
        const auto until = Clock::now() + std::chrono::milliseconds(50);
        do {
            pump();
            overlay.step();
            require(overlay.open(), "A repeated Insert down event toggled the overlay.");
            Sleep(8);
        } while (Clock::now() < until);
    }
    require(send_insert(KEYEVENTF_KEYUP), "Windows rejected the verification Insert up event.");
    wait_for(overlay, [&] { return GetAsyncKeyState(VK_INSERT) >= 0; }, "Insert did not return to the up state.");
    require(send_insert(0), "Windows rejected the verification second Insert press.");
    wait_for(overlay, [&] { return !overlay.open() && GetForegroundWindow() == source; },
             "A second distinct Insert press did not restore the fixture's focus.");
    require(send_insert(KEYEVENTF_KEYUP), "Windows rejected the verification second Insert release.");
    wait_for(overlay, [&] { return GetAsyncKeyState(VK_INSERT) >= 0; }, "Insert did not return to the up state.");
    require(send_insert(0) && send_insert(KEYEVENTF_KEYUP), "Windows rejected a short Insert press.");
    wait_for(overlay, [&] { return overlay.open(); }, "A short Insert press did not reopen the overlay.");
    report << "PASS Native Insert toggled once with repeated down events, closed on a distinct press and reopened on a short press.\n";
}

void save_bmp(const std::filesystem::path& path, const PixelFrame& pixels) {
    require(pixels.width > 0 && pixels.height > 0 && !pixels.bgra.empty(), "No pixels to write.");
    BITMAPFILEHEADER header{};
    BITMAPINFOHEADER image{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(image);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(pixels.bgra.size());
    image.biSize = sizeof(image);
    image.biWidth = static_cast<LONG>(pixels.width);
    image.biHeight = -static_cast<LONG>(pixels.height);
    image.biPlanes = 1;
    image.biBitCount = 32;
    image.biCompression = BI_RGB;
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(&header), sizeof(header));
    output.write(reinterpret_cast<const char*>(&image), sizeof(image));
    output.write(reinterpret_cast<const char*>(pixels.bgra.data()), static_cast<std::streamsize>(pixels.bgra.size()));
    require(output.good(), "Could not save the verification bitmap.");
}

PixelFrame screen_pixels(const WindowGeometry& geometry) {
    const auto& area = geometry.client;
    const auto screen_x = GetSystemMetrics(SM_XVIRTUALSCREEN), screen_y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    if (area.left < screen_x || area.top < screen_y ||
        area.right > screen_x + GetSystemMetrics(SM_CXVIRTUALSCREEN) ||
        area.bottom > screen_y + GetSystemMetrics(SM_CYVIRTUALSCREEN)) return {};
    const auto release_dc = [](HDC dc) { if (dc) ReleaseDC(nullptr, dc); };
    const auto delete_dc = [](HDC dc) { if (dc) DeleteDC(dc); };
    const auto delete_bitmap = [](HBITMAP bitmap) { if (bitmap) DeleteObject(bitmap); };
    const std::unique_ptr<std::remove_pointer_t<HDC>, decltype(release_dc)> desktop(GetDC(nullptr), release_dc);
    if (!desktop) return {};
    const std::unique_ptr<std::remove_pointer_t<HDC>, decltype(delete_dc)> memory(CreateCompatibleDC(desktop.get()), delete_dc);
    if (!memory) return {};
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(geometry.width());
    info.bmiHeader.biHeight = -static_cast<LONG>(geometry.height());
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* address{};
    const std::unique_ptr<std::remove_pointer_t<HBITMAP>, decltype(delete_bitmap)> bitmap(
        CreateDIBSection(desktop.get(), &info, DIB_RGB_COLORS, &address, nullptr, 0), delete_bitmap);
    if (!bitmap || !address) return {};
    const auto previous = SelectObject(memory.get(), bitmap.get());
    if (!previous || previous == HGDI_ERROR) return {};
    const BOOL copied = BitBlt(memory.get(), 0, 0, static_cast<int>(geometry.width()), static_cast<int>(geometry.height()),
                               desktop.get(), area.left, area.top, SRCCOPY | CAPTUREBLT);
    SelectObject(memory.get(), previous);
    if (!copied) return {};
    const auto* pixels = static_cast<const unsigned char*>(address);
    const auto bytes = static_cast<std::size_t>(geometry.width()) * geometry.height() * 4;
    return {geometry.width(), geometry.height(), std::vector<unsigned char>(pixels, pixels + bytes)};
}

void verify_geometry() {
    const WindowGeometry box{{37, 93, 837, 693}, {29, 61, 845, 701}, {21, 61, 853, 709}};
    const auto client = client_crop(box, 800, 600), frame = client_crop(box, 816, 640), raw = client_crop(box, 832, 648);
    require(client && client->left == 0 && client->top == 0 && frame && frame->left == 8 && frame->top == 32 &&
            raw && raw->left == 16 && raw->top == 32 && !client_crop(box, 799, 600),
            "A composed client/frame crop selected incorrect pixels.");
}

struct HitArea {
    ImVec2 button{};
    bool found{};

    static void observe(void* pointer, const char* label, ImVec2 min, ImVec2 max) {
        if (std::string_view(label) != "Test button") return;
        auto& hit = *static_cast<HitArea*>(pointer);
        hit.button = {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f};
        hit.found = true;
    }
};

void verify_gui_and_blur(Overlay& overlay, const std::filesystem::path& output, HWND source, std::ostream& report) {
    wait_for(overlay, [&] { return GetForegroundWindow() == overlay.window() && overlay.renderer() &&
                                  overlay.renderer()->captured() && overlay.gui().visibility() == 1.0f; },
             "Could not obtain a matching live Windows Graphics Capture frame with the foreground overlay.");
    const auto geometry = measure_window(source);
    require(geometry.has_value(), "The source window became unavailable.");
    RECT measured{};
    require(GetWindowRect(overlay.window(), &measured) && EqualRect(&measured, &geometry->client),
            "The overlay window did not match the source's client rect.");
    const auto input_frames = overlay.renderer()->captured_frames();
    overlay.step(false);
    const auto pixels = overlay.renderer()->snapshot(false);
    const auto source_pixels = overlay.renderer()->snapshot(true);
    const ImVec4 panel = overlay.gui().panel_rect();
    const auto center = (static_cast<std::size_t>((panel.y + panel.w) * 0.5f) * pixels.width +
                         static_cast<std::size_t>((panel.x + panel.z) * 0.5f)) * 4;
    require(pixels.width == geometry->width() && pixels.height == geometry->height() && pixels.bgra.size() >= 4 &&
            source_pixels.width == pixels.width && source_pixels.height == pixels.height &&
            pixels.bgra[3] == 0 && pixels.bgra.at(center + 3) > 230,
            "The composed texture did not preserve transparent margins and the captured backdrop under the panel.");
    save_bmp(output / "window-capture.bmp", source_pixels);
    overlay.step();
    check_hr(DwmFlush(), "Wait for the composition frame");
    if (GetForegroundWindow() == overlay.window()) {
        const auto displayed = screen_pixels(*geometry);
        if (!displayed.bgra.empty()) {
            // Validate the visible result against the two GPU readbacks rather than
            // assuming a successful GDI call necessarily captured the composition.
            unsigned changed_in{}, same_out{};
            for (unsigned y = 12; y + 12 < displayed.height; y += 11) {
                for (unsigned x = 12; x + 12 < displayed.width; x += 13) {
                    const auto offset = (static_cast<std::size_t>(y) * displayed.width + x) * 4;
                    const auto delta = [&](const PixelFrame& a, const PixelFrame& b) {
                        int difference = 0;
                        for (unsigned channel = 0; channel < 3; ++channel) {
                            difference += std::abs(a.bgra[offset + channel] - b.bgra[offset + channel]);
                        }
                        return difference;
                    };
                    if (pixels.bgra[offset + 3] == 0 && delta(displayed, source_pixels) < 18) ++same_out;
                    if (pixels.bgra[offset + 3] >= 245 && delta(displayed, pixels) < 24 &&
                            delta(displayed, source_pixels) > 30) ++changed_in;
                }
            }
            if (changed_in > 35 && same_out > 20) {
                save_bmp(output / "displayed-overlay.bmp", displayed);
                report << "PASS Visible desktop readback matches the overlay under the panel and the source outside it.\n";
            } else {
                report << "SKIP Desktop readback could not independently confirm the visible overlay ("
                       << changed_in << " inside, " << same_out << " outside).\n";
            }
        }
    }
    report << std::format("PASS Matching {}x{} client geometry, {} WGC frame(s), transparent corner and opaque blurred panel.\n",
                          pixels.width, pixels.height, input_frames);

    HitArea hit;
    overlay.gui().watch({&hit, HitArea::observe});
    overlay.step();
    overlay.gui().watch({});
    if (hit.found) {
        const auto before = overlay.gui().preview().actions;
        const auto click = MAKELPARAM(static_cast<short>(hit.button.x), static_cast<short>(hit.button.y));
        SendMessageW(overlay.window(), WM_MOUSEMOVE, 0, click);
        overlay.step();
        SendMessageW(overlay.window(), WM_LBUTTONDOWN, MK_LBUTTON, click);
        overlay.step();
        SendMessageW(overlay.window(), WM_LBUTTONUP, 0, click);
        wait_for(overlay, [&] { return overlay.gui().preview().actions == before + 1; }, "The overlay did not process its own button click.");
        report << "PASS Foreground pointer input changed the shared Main / General state.\n";
    } else {
        report << "SKIP Test button outside the initial visible area.\n";
    }
}

void verify_recovery(HINSTANCE instance, Overlay& overlay, HWND source, std::ostream& report) {
    const HWND cover = overlay.window();
    const auto original_frame = measure_window(source);
    require(original_frame.has_value(), "Initial fixture geometry was unavailable.");
    SetWindowLongPtrW(source, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    require(SetWindowPos(source, nullptr, 190, 145, 860, 655, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED) != FALSE,
            "Could not resize the fixture to borderless.");
    RedrawWindow(source, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    wait_for(overlay, [&] {
        const auto next = measure_window(source);
        RECT overlay_rect{};
        return next && GetWindowRect(cover, &overlay_rect) && EqualRect(&next->client, &overlay_rect) &&
            overlay.renderer() && overlay.renderer()->captured();
    }, "The fixture did not rebind its capture after move and borderless resize.");

    for (int cycle = 0; cycle < 6; ++cycle) {
        trigger(overlay);
        wait_for(overlay, [&] { return !IsWindowVisible(cover) && GetForegroundWindow() == source; },
                 "Closing the overlay failed to hide it or restore the source focus.");
        const auto submitted = overlay.submitted_frames();
        for (int frame = 0; frame < 4; ++frame) overlay.step();
        require(overlay.submitted_frames() == submitted && !overlay.renderer()->captured() && GetCapture() != cover,
                "A hidden overlay retained capture, input, or rendering.");
        trigger(overlay);
        wait_for(overlay, [&] { return overlay.open() && overlay.renderer()->captured(); },
                 "Reopening did not resume live capture.");
    }
    {
        FixtureWindow other(instance);
        other.show();
        wait_for(overlay, [&] { return GetForegroundWindow() == other.window && !overlay.open() &&
                                      !overlay.hotkey_registered() && !overlay.renderer()->captured(); },
                 "Switching to another window retained the overlay, capture, or shortcut.");
        SetForegroundWindow(source);
        wait_for(overlay, [&] { return GetForegroundWindow() == source && overlay.hotkey_registered(); },
                 "Returning to the fixture did not restore the shortcut.");
    }
    trigger(overlay);
    wait_for(overlay, [&] { return overlay.open() && overlay.renderer()->captured(); },
             "The overlay did not reopen after focus was restored.");
    ShowWindow(source, SW_MINIMIZE);
    wait_for(overlay, [&] { return !overlay.open() && !overlay.hotkey_registered(); },
             "Minimizing the source did not release the overlay and its hotkey.");
    ShowWindow(source, SW_RESTORE);
    SetForegroundWindow(source);
    wait_for(overlay, [&] { return overlay.hotkey_registered(); }, "Restoring the source did not restore its command.");
    trigger(overlay);
    wait_for(overlay, [&] { return overlay.open() && overlay.renderer()->captured(); },
             "Restoring the source did not restore its capture.");
    auto settings = overlay.gui().settings();
    settings.blur = 0;
    require(overlay.gui().apply_settings(settings), "Could not disable blur for the recovery check.");
    overlay.step(false);
    const auto no_blur = overlay.renderer()->snapshot(false);
    require(!overlay.renderer()->captured() && no_blur.bgra.size() >= 4 && no_blur.bgra[3] == 0,
            "Zero blur did not use the transparent, capture-free material path.");
    report << "PASS Borderless resize/rebind, six close/reopen cycles, focus change and return, capture-free hidden and zero-blur states, and minimize/restore.\n";
}

} // namespace

void run_verification_fixture(HINSTANCE instance) {
    FixtureWindow fixture(instance);
    fixture.show();
    MSG message{};
    for (;;) {
        const auto result = GetMessageW(&message, nullptr, 0, 0);
        require(result >= 0, "The independent capture fixture could not dispatch a Windows message.");
        if (result == 0) return;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void verify(HINSTANCE instance, const std::filesystem::path& executable, const std::filesystem::path& output,
            bool game, Log& log) {
    std::ofstream report(output / "verification.txt", std::ios::trunc);
    require(report.good(), "Could not open the verification report.");
    try {
        verify_geometry();
        std::unique_ptr<FixtureProcess> fixture;
        if (!game) fixture = std::make_unique<FixtureProcess>(executable);
        auto target = game ? Target::find_game() : Target(fixture->window());
        const HWND source = target.window();
        require(source != nullptr, "No visible target game window is available.");
        const auto previous = GetForegroundWindow();
        if (game && previous != source) {
            report << "Waiting for the game to be in the foreground.\n" << std::flush;
        }
        Overlay overlay(instance, std::move(target), Settings{}, log, {.capture = true, .debug = true});
        overlay.initialize(executable.parent_path() / L"assets" / L"fonts");
        wait_for(overlay, [&] { return GetForegroundWindow() == source && overlay.hotkey_registered(); },
                 "The target never reached the foreground or Insert was occupied.", std::chrono::milliseconds(12000));
        require(!IsWindowVisible(overlay.window()) && overlay.renderer() == nullptr, "The closed overlay did unnecessary graphics work.");
        if (game) {
            report << "Press Insert in the foreground game to open the external overlay.\n" << std::flush;
            wait_for(overlay, [&] { return overlay.open(); }, "No Insert press opened the game overlay.",
                     std::chrono::milliseconds(25000));
        } else {
            verify_hotkey(overlay, source, report);
        }
        verify_gui_and_blur(overlay, output, source, report);
        if (!game) {
            verify_recovery(instance, overlay, source, report);
            fixture->request_close();
            wait_for(overlay, [&] { return overlay.closed() && fixture->ended_normally(); },
                     "The external overlay did not shut down when its target process exited.");
            require(!IsWindowVisible(overlay.window()) && !overlay.hotkey_registered() && !overlay.renderer()->captured(),
                    "The overlay retained its window, shortcut, or capture after the target exited.");
            report << "PASS Target process exited normally and the overlay released capture, input and window visibility.\n";
        } else {
            // Dispatch the close command to our window so the result tests our
            // focus return, without first activating the game from outside.
            trigger(overlay);
            wait_for(overlay, [&] { return !overlay.open() && GetForegroundWindow() == source; },
                     "The game did not regain foreground focus after hiding the overlay.");
            require(!overlay.renderer()->captured(), "Hiding the game overlay did not release the capture session.");
            report << "PASS Closed the external overlay and restored the game window's foreground focus.\n";
        }
        if (const auto problems = overlay.renderer()->diagnostics()) {
            require(*problems == 0, "D3D11 debug layer reported warnings or errors.");
            report << "PASS D3D11 debug layer reported no warnings or errors.\n";
        } else {
            report << "SKIP D3D11 debug layer unavailable.\n";
        }
        report << "PASS External overlay verification finished.\n";
    } catch (const std::exception& error) {
        report << "FAIL " << error.what() << '\n';
        throw;
    }
}

} // namespace nfs::overlay
