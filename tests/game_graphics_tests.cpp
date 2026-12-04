#include "present_call.hpp"
#include "runtime.hpp"

#include <d3d11sdklayers.h>

#include <array>
#include <iostream>

namespace {

using nfs::check_hr;
using nfs::dx11::ComPtr;
using nfs::game::BindingId;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Keys {
    std::array<unsigned, 256> down{}, up{};
};

LRESULT CALLBACK game_window(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* keys = reinterpret_cast<Keys*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (keys && wparam < 256) {
        if (message == WM_KEYDOWN) ++keys->down[wparam];
        if (message == WM_KEYUP) ++keys->up[wparam];
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

void drain_messages() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
}

void key(HWND window, WPARAM value, bool down) {
    const LPARAM scan = static_cast<LPARAM>(MapVirtualKeyW(static_cast<UINT>(value), MAPVK_VK_TO_VSC)) << 16;
    const LPARAM edge = down ? 0 : (LPARAM{3} << 30);
    SendMessageW(window, down ? WM_KEYDOWN : WM_KEYUP, value, scan | edge | 1);
}

void tap(HWND window, WPARAM value) {
    key(window, value, true);
    key(window, value, false);
}

void verify_target_changes(const std::filesystem::path& fonts, const std::filesystem::path& evidence) {
    Keys keys;
    const auto instance = GetModuleHandleW(nullptr);
    const wchar_t* name = L"NfsGraphicsReliabilityTest";
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpszClassName = name;
    cls.lpfnWndProc = game_window;
    require(RegisterClassW(&cls) != 0, "Could not register the test window");
    const auto window = CreateWindowExW(WS_EX_TOOLWINDOW, name, L"NFS graphics test", WS_POPUP,
        0, 0, 960, 540, nullptr, nullptr, instance, &keys);
    require(window != nullptr, "Could not create the test window");
    ShowWindow(window, SW_SHOWNOACTIVATE);

    DXGI_SWAP_CHAIN_DESC settings{};
    settings.BufferDesc.Width = 960;
    settings.BufferDesc.Height = 540;
    settings.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    settings.SampleDesc.Count = settings.BufferCount = 1;
    settings.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    settings.OutputWindow = window;
    settings.Windowed = TRUE;
    settings.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    ComPtr<IDXGISwapChain> chain;
    ComPtr<ID3D11Device> device;
    const auto create = [&](UINT flags) {
        return D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            nullptr, 0, D3D11_SDK_VERSION, &settings, &chain, &device, nullptr, nullptr);
    };
    auto result = create(D3D11_CREATE_DEVICE_DEBUG | D3D11_CREATE_DEVICE_BGRA_SUPPORT);
    if (result == DXGI_ERROR_SDK_COMPONENT_MISSING) result = create(D3D11_CREATE_DEVICE_BGRA_SUPPORT);
    check_hr(result, "Create the standalone D3D11 test chain");

    ComPtr<ID3D11InfoQueue> debug;
    if (SUCCEEDED(device.As(&debug))) {
        D3D11_MESSAGE_SEVERITY ignored[]{D3D11_MESSAGE_SEVERITY_INFO, D3D11_MESSAGE_SEVERITY_MESSAGE};
        D3D11_INFO_QUEUE_FILTER filter{};
        filter.DenyList.NumSeverities = 2;
        filter.DenyList.pSeverityList = ignored;
        check_hr(debug->AddStorageFilterEntries(&filter), "Filter informational D3D11 messages");
        debug->ClearStoredMessages();
    }

    // The production runtime is process-lived. This test never submits an INI save.
    auto& runtime = *new nfs::game::Runtime(fonts, evidence / "unused.ini",
        {.settings={}, .status=nfs::SettingsStatus::unreadable}, evidence / "target.log");
    unsigned presents{};
    const auto frame = [&]() {
        drain_messages();
        BindingId binding{};
        HRESULT actual{};
        const auto calls_before = presents;
        const auto returned = nfs::game::call_present([&] { return runtime.before_present(*chain.Get()); },
            [&] { ++presents; return actual = chain->Present(0, 0); },
            [&](BindingId completed, HRESULT status) {
                binding = completed;
                runtime.after_present(completed, status);
            });
        require(presents == calls_before + 1 && returned == actual, "Original Present result or call count changed");
        check_hr(returned, "Present the standalone test frame");
        drain_messages();
        return binding;
    };
    const auto resize = [&](DXGI_FORMAT format) {
        check_hr(chain->ResizeBuffers(0, 960, 540, format, 0), "Change format on the bound swap chain");
    };

    key(window, 'W', true); // Held by the game when the menu opens.
    BindingId original{};
    for (unsigned attempt = 0; attempt < 120; ++attempt) {
        original = frame();
        SendMessageW(window, WM_SETFOCUS, 0, 0);
        const auto before = keys.down[VK_INSERT];
        tap(window, VK_INSERT);
        if (original && keys.down[VK_INSERT] == before) break;
        original = {};
        Sleep(5);
    }
    require(original != 0, "Runtime did not open the menu");
    require(frame() == original, "The SDR menu did not render on the expected binding");
    tap(window, 'A');
    require(keys.down['A'] == 0 && keys.up['A'] == 0, "SDR menu failed to capture its key");
    SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(100, 100));
    require(GetCapture() == window, "Test could not establish menu mouse capture");

    resize(DXGI_FORMAT_R10G10B10A2_UNORM);
    const auto invalid = frame();
    require(invalid == original, "An unsupported back buffer retired the valid Present binding");
    require(GetCapture() != window, "Unsupported graphics left mouse capture active");
    SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(100, 100));
    tap(window, VK_INSERT);
    key(window, 'W', false);
    tap(window, 'D');
    require(keys.down['W'] == 1 && keys.up['W'] == 1, "The game lost its held key release");
    require(keys.down['D'] == 1 && keys.up['D'] == 1, "Unsupported graphics blocked gameplay input");
    require(frame() == original, "The binding was unstable while the target was unsupported");

    resize(DXGI_FORMAT_B8G8R8A8_UNORM);
    require(frame() == original, "SDR restoration did not preserve the binding");
    SendMessageW(window, WM_SETFOCUS, 0, 0); // Keep the fixture independent of foreground activation.
    tap(window, 'W');
    require(keys.down['W'] == 2 && keys.up['W'] == 2, "Menu reopened automatically after restoration");
    tap(window, VK_INSERT);
    require(frame() == original, "SDR menu failed to render after restoration");
    tap(window, 'A');
    require(keys.down['A'] == 0 && keys.up['A'] == 0, "SDR restoration did not restore the shortcut and capture");

    require(!debug || debug->GetNumStoredMessages() == 0, "D3D11 reported a target or state warning");
    DestroyWindow(window);
    std::cout << "SDR to 10-bit to BGRA kept the binding, original Present and gameplay input. Presents: "
              << presents << '\n';
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        require(argc == 3, "Expected fonts and evidence directories");
        verify_target_changes(argv[1], argv[2]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
