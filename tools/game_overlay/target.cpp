#include "target.hpp"

#include <dwmapi.h>
#include <TlHelp32.h>

#include <array>
#include <stdexcept>

namespace nfs::overlay {
namespace {

bool usable_window(HWND window, DWORD pid) {
    DWORD owner{};
    return GetWindowThreadProcessId(window, &owner) != 0 && owner == pid &&
        IsWindowVisible(window) && GetWindow(window, GW_OWNER) == nullptr &&
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) == 0;
}

DWORD owner_of(HWND window) {
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    return pid;
}

} // namespace

std::optional<RECT> client_crop(const WindowGeometry& geometry, long width, long height) {
    if (width <= 0 || height <= 0 || geometry.client.right <= geometry.client.left ||
        geometry.client.bottom <= geometry.client.top) return std::nullopt;
    const auto fit = [&](const RECT& reference) -> std::optional<RECT> {
        if (reference.right - reference.left != width || reference.bottom - reference.top != height) {
            return std::nullopt;
        }
        const RECT crop{geometry.client.left - reference.left, geometry.client.top - reference.top,
                        geometry.client.right - reference.left, geometry.client.bottom - reference.top};
        if (crop.left < 0 || crop.top < 0 || crop.right > width || crop.bottom > height) return std::nullopt;
        return crop;
    };
    if (auto crop = fit(geometry.client)) return crop;
    if (auto crop = fit(geometry.frame)) return crop;
    return fit(geometry.window);
}

std::optional<WindowGeometry> measure_window(HWND window) {
    if (!window || !IsWindowVisible(window) || IsIconic(window)) return std::nullopt;
    DWORD cloaked{};
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return std::nullopt;
    }
    WindowGeometry geometry;
    RECT client{};
    if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0 ||
        !GetWindowRect(window, &geometry.window)) return std::nullopt;
    POINT origin{};
    if (!ClientToScreen(window, &origin)) return std::nullopt;
    geometry.client = {origin.x, origin.y, origin.x + client.right, origin.y + client.bottom};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &geometry.frame, sizeof(RECT)))) {
        geometry.frame = geometry.window;
    }
    return geometry;
}

Target::Target(DWORD pid, HWND window)
    : process_(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid)), pid_(pid), window_(window) {
    if (!process_) throw std::runtime_error("The target process is no longer available on this desktop.");
    std::array<wchar_t, 32768> name{};
    auto length = static_cast<DWORD>(name.size());
    if (!QueryFullProcessImageNameW(process_.get(), 0, name.data(), &length)) {
        throw std::runtime_error("Windows could not identify the target executable.");
    }
    executable_ = std::wstring_view(name.data(), length);
}

Target::Target(HWND window) : Target(owner_of(window), window) {}

Target Target::find_game() {
    const auto snapshot_id = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot_id == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not enumerate Windows processes.");
    const Handle snapshot(snapshot_id);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot.get(), &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, L"NFS16.exe") != 0) continue;
            Target candidate(entry.th32ProcessID, nullptr);
            if (candidate.window()) return candidate;
        } while (Process32NextW(snapshot.get(), &entry));
    }
    throw std::runtime_error("Open Need for Speed through Steam and wait for its game window, then start the overlay.");
}

bool Target::alive() const { return WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT; }

HWND Target::window() {
    if (!usable_window(window_, pid_)) window_ = find_window();
    return window_;
}

HWND Target::find_window() const {
    struct Search {
        DWORD pid;
        HWND best{};
        unsigned long long area{};
    } search{pid_};
    EnumWindows([](HWND hwnd, LPARAM context) -> BOOL {
        auto& found = *reinterpret_cast<Search*>(context);
        if (!usable_window(hwnd, found.pid)) return TRUE;
        RECT client{};
        if (!GetClientRect(hwnd, &client) || client.right <= 0 || client.bottom <= 0) return TRUE;
        const auto area = static_cast<unsigned long long>(client.right) * static_cast<unsigned>(client.bottom);
        if (area > found.area) {
            found.area = area;
            found.best = hwnd;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.best;
}

} // namespace nfs::overlay
