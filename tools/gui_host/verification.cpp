#define IMGUI_DEFINE_MATH_OPERATORS
#include "host.hpp"
#include "settings_storage.hpp"

#include "geometry.hpp"

#include <imgui_internal.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <fstream>
#include <map>
#include <limits>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace nfs::host {
namespace {

constexpr float step = 1.0f / 60.0f;
constexpr float scene_time = 5.0f;

void require(bool passed, std::string_view check) {
    if (!passed) throw std::runtime_error(std::string(check));
}

struct Bounds {
    ImVec2 min, max;
};

class Driver {
public:
    explicit Driver(Host& host) : host_(host) {
        host_.ui().watch({this, observe});
        SendMessageW(host_.window(), WM_SETFOCUS, 0, 0);
    }
    ~Driver() { host_.ui().watch({}); }

    void frames(int amount = 1, bool effects = true) {
        for (int frame = 0; frame < amount; ++frame) {
            bounds_.clear();
            host_.frame(scene_time, step, effects);
        }
    }
    [[nodiscard]] Bounds bounds(std::string_view item) const {
        const auto found = bounds_.find(item);
        if (found == bounds_.end()) throw std::runtime_error(std::format("Expected visible control: {}", item));
        return found->second;
    }
    [[nodiscard]] bool visible(std::string_view item) const { return bounds_.contains(item); }

    void move(float x, float y, WPARAM flags = 0) const {
        SendMessageW(host_.window(), WM_MOUSEMOVE, flags, at(x, y));
    }
    void down(float x, float y) const { SendMessageW(host_.window(), WM_LBUTTONDOWN, MK_LBUTTON, at(x, y)); }
    void up(float x, float y) const { SendMessageW(host_.window(), WM_LBUTTONUP, 0, at(x, y)); }
    void click(float x, float y) {
        move(x, y);
        frames();
        down(x, y);
        frames();
        up(x, y);
        frames(3);
    }
    void click(std::string_view item, float portion = 0.5f) {
        const auto region = bounds(item);
        click(std::lerp(region.min.x, region.max.x, portion), (region.min.y + region.max.y) * 0.5f);
    }
    void key(WPARAM vk) {
        const LPARAM scan = static_cast<LPARAM>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC)) << 16;
        unmodified_key_message(WM_KEYDOWN, vk, 1 | scan);
        frames();
        unmodified_key_message(WM_KEYUP, vk, 1 | scan | (1LL << 30) | (1LL << 31));
        frames(3);
    }
    void unmodified_key_message(UINT message, WPARAM vk, LPARAM data) const {
        std::array<BYTE, 256> original{};
        require(GetKeyboardState(original.data()) != 0, "Could not read the test thread keyboard state");
        auto unmodified = original;
        // A synthetic SendMessage leaves the input queue's modifier state intact.
        for (const int modifier : {VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL,
                                   VK_MENU, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN}) {
            unmodified[modifier] &= 0x7f;
        }
        require(SetKeyboardState(unmodified.data()) != 0, "Could not isolate the synthetic key modifiers");
        SendMessageW(host_.window(), message, vk, data);
        require(SetKeyboardState(original.data()) != 0, "Could not restore the test thread keyboard state");
    }
    void wheel(float x, float y, short amount) {
        move(x, y);
        frames();
        POINT screen{static_cast<LONG>(x), static_cast<LONG>(y)};
        ClientToScreen(host_.window(), &screen);
        SendMessageW(host_.window(), WM_MOUSEWHEEL, MAKEWPARAM(0, amount), at(static_cast<float>(screen.x),
                                                                             static_cast<float>(screen.y)));
        frames(5);
    }
    void type(std::wstring_view text) {
        for (const auto character : text) SendMessageW(host_.window(), WM_CHAR, character, 1);
        frames(3);
    }
    void paste_shortcut() {
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiMod_Ctrl, true);
        io.AddKeyEvent(ImGuiKey_V, true);
        frames(2);
        io.AddKeyEvent(ImGuiKey_V, false);
        io.AddKeyEvent(ImGuiMod_Ctrl, false);
        frames(2);
    }
    void dpi(unsigned value) {
        RECT retained{};
        GetWindowRect(host_.window(), &retained);
        SendMessageW(host_.window(), WM_DPICHANGED, MAKEWPARAM(value, value), reinterpret_cast<LPARAM>(&retained));
        frames(3);
    }
    [[nodiscard]] bool popup() const { return !GImGui->OpenPopupStack.empty(); }

private:
    static LPARAM at(float x, float y) {
        return MAKELPARAM(static_cast<short>(x), static_cast<short>(y));
    }
    static void observe(void* user, const char* label, ImVec2 min, ImVec2 max) {
        auto& self = *static_cast<Driver*>(user);
        self.bounds_.insert_or_assign(label, Bounds{min, max});
    }
    Host& host_;
    std::map<std::string_view, Bounds, std::less<>> bounds_;
};

class ClipboardFixture {
public:
    ClipboardFixture() : platform_(ImGui::GetPlatformIO()), get_(platform_.Platform_GetClipboardTextFn),
        set_(platform_.Platform_SetClipboardTextFn), data_(platform_.Platform_ClipboardUserData) {
        platform_.Platform_ClipboardUserData = &text;
        platform_.Platform_GetClipboardTextFn = [](ImGuiContext* context) -> const char* {
            return static_cast<std::string*>(context->PlatformIO.Platform_ClipboardUserData)->c_str();
        };
        platform_.Platform_SetClipboardTextFn = [](ImGuiContext* context, const char* content) {
            *static_cast<std::string*>(context->PlatformIO.Platform_ClipboardUserData) = content;
        };
    }
    ~ClipboardFixture() {
        platform_.Platform_GetClipboardTextFn = get_;
        platform_.Platform_SetClipboardTextFn = set_;
        platform_.Platform_ClipboardUserData = data_;
    }
    std::string text;

private:
    ImGuiPlatformIO& platform_;
    const char* (*get_)(ImGuiContext*);
    void (*set_)(ImGuiContext*, const char*);
    void* data_;
};

double texture_detail(const Pixels& pixels, ImVec4 panel) {
    const unsigned x0 = static_cast<unsigned>(panel.x) + 12, y0 = static_cast<unsigned>(panel.y) + 120;
    const unsigned x1 = static_cast<unsigned>(panel.x) + 133, y1 = static_cast<unsigned>(panel.y) + 291;
    double total = 0;
    for (unsigned y = y0; y < y1; ++y) {
        for (unsigned x = x0; x < x1; ++x) {
            const auto index = (static_cast<std::size_t>(y) * pixels.width + x) * 4;
            for (unsigned channel = 0; channel < 3; ++channel) {
                const int pixel = pixels.rgba[index + channel];
                total += std::abs(pixel - pixels.rgba[index + channel + 4]);
                total += std::abs(pixel - pixels.rgba[index + channel + pixels.width * 4]);
            }
        }
    }
    return total;
}

bool same_outside(const Pixels& first, const Pixels& second, ImVec4 panel) {
    const auto unchanged = [&](std::size_t from, std::size_t to) {
        return std::equal(first.rgba.data() + from, first.rgba.data() + to, second.rgba.data() + from);
    };
    if (first.width != second.width || first.height != second.height) return false;
    const auto left = static_cast<unsigned>(std::max(0.0f, panel.x - 2.0f));
    const auto right = static_cast<unsigned>(std::min(static_cast<float>(first.width), panel.z + 2.0f));
    for (unsigned y = 0; y < first.height; ++y) {
        const std::size_t start = static_cast<std::size_t>(y) * first.width * 4;
        const std::size_t end = start + first.width * 4;
        if (static_cast<float>(y) < panel.y - 2 || static_cast<float>(y) > panel.w + 2) {
            if (!unchanged(start, end)) return false;
        } else if (!unchanged(start, start + left * 4) || !unchanged(start + right * 4, end)) {
            return false;
        }
    }
    return true;
}

struct RailPixels {
    int left{}, right{};
    float thumb{};
};

RailPixels find_rail(const Pixels& pixels, Bounds item) {
    constexpr int none = (std::numeric_limits<int>::max)();
    const auto row = static_cast<unsigned>((item.min.y + item.max.y) * 0.5f);
    int left = none, right = -1, thumb_min = none, thumb_max = -1;
    for (int x = static_cast<int>(item.min.x); x < static_cast<int>(item.max.x); ++x) {
        const auto offset = (static_cast<std::size_t>(row) * pixels.width + static_cast<unsigned>(x)) * 4;
        const auto* rgb = pixels.rgba.data() + offset;
        if ((rgb[0] == 52 && rgb[1] == 59 && rgb[2] == 75) ||
            (rgb[0] >= 245 && rgb[1] >= 150 && rgb[1] <= 179 && rgb[2] >= 92 && rgb[2] <= 122)) {
            left = std::min(left, x);
            right = std::max(right, x);
        }
        if (rgb[0] >= 234 && rgb[1] >= 234 && rgb[2] >= 227) {
            thumb_min = std::min(thumb_min, x);
            thumb_max = std::max(thumb_max, x);
        }
    }
    require(thumb_min != none && right >= 0,
            std::format("Could not locate the painted rail and thumb at y={} (rail end {}, thumb end {})", row, right, thumb_max));
    return {std::min(left, thumb_min), std::max(right, thumb_max),
            static_cast<float>(thumb_min + thumb_max) * 0.5f + 0.5f};
}

void exercise_slider_geometry(Host& host, Driver& driver, const std::filesystem::path& evidence, std::ostream& report) {
    auto& ui = host.ui();
    const auto& preview = ui.preview();
    const auto float_box = driver.bounds("Test float slider"), int_box = driver.bounds("Test integer slider");
    const auto initial = host.renderer().capture();
    const auto float_rail = find_rail(initial, float_box), int_rail = find_rail(initial, int_box);
    const float scale = ImGui::GetStyle().FontScaleDpi;
    require(float_rail.left == int_rail.left && float_rail.right == int_rail.right &&
            static_cast<float>(float_rail.right - float_rail.left) > 400 * scale,
            "Float and integer tracks disagree in the rendered pixels");
    const auto rail = gui::slider_rail(float_box.min.x, float_box.max.x, 7.0f * scale);
    for (const float fraction : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        const float position = rail.at(fraction);
        driver.click(position + (fraction == 1.0f ? 1.0f : 0.0f), (float_box.min.y + float_box.max.y) * 0.5f);
        driver.click(position + (fraction == 1.0f ? 1.0f : 0.0f), (int_box.min.y + int_box.max.y) * 0.5f);
        driver.move(15, 15);
        driver.frames(16);
        const auto frame = host.renderer().capture();
        require(std::abs(preview.test_float - 100.0f * fraction) < 0.3f &&
                preview.test_integer == static_cast<int>(fraction * 12) &&
                std::abs(find_rail(frame, float_box).thumb - position) < 1.7f &&
                std::abs(find_rail(frame, int_box).thumb - position) < 1.7f,
                std::format("Incorrect slider value or rendered marker at fraction {}", fraction));
    }
    const float y = (float_box.min.y + float_box.max.y) * 0.5f;
    driver.move(rail.at(0.23), y);
    driver.frames();
    driver.down(rail.at(0.23), y);
    driver.frames();
    driver.up(rail.at(0.81), y);
    driver.frames();
    require(std::abs(preview.test_float - 81.0f) < 0.4f &&
            std::abs(find_rail(host.renderer().capture(), float_box).thumb - rail.at(0.81)) < 2.5f,
            "The slider missed the final release sample or lagged behind it");

    const auto settings_file = evidence / "settings-fixture.ini";
    const auto saved = ui.settings();
    auto fixture = saved;
    fixture.blur = 100;
    fixture.opacity = 74;
    fixture.menu_key = VK_F9;
    require(save_settings(settings_file, fixture), "Could not write the native reload fixture");
    const auto loaded = load_settings(settings_file);
    require(loaded.status == SettingsStatus::loaded, "Could not read the native reload fixture");
    require(ui.apply_settings(loaded.settings), "Could not apply the reloaded slider settings");
    driver.frames(28);
    const auto blur = driver.bounds("Background blur");
    require(std::abs(find_rail(host.renderer().capture(), blur).thumb -
                     gui::slider_rail(blur.min.x, blur.max.x, 7.0f * scale).last) < 1.7f,
            "Reloaded 100% blur did not reach the painted rail end");
    driver.key(VK_INSERT);
    require(ui.visible(), "Old hotkey remained active after loading settings");
    driver.key(VK_F9);
    require(!ui.visible(), "Configured F9 could not close the menu");
    driver.key(VK_F9);
    require(ui.apply_settings(saved), "Could not restore the slider settings");
    driver.frames(24);
    report << std::format("PASS Painted float/int tracks share [{}, {}] px; endpoints, quartiles, release-only drag, reload to 100% and configured F9.\n",
                          float_rail.left, float_rail.right);
}

void exercise_blur(Host& host, Driver& driver, const std::filesystem::path& evidence, std::ostream& report) {
    const auto saved = host.ui().settings();
    auto settings = saved;
    settings.opacity = 55;
    settings.blur = 0;
    require(host.ui().apply_settings(settings), "Could not disable blur");
    driver.frames(28, false);
    const auto raw = host.renderer().capture();
    const auto panel = host.ui().panel_rect();
    const float scale = ImGui::GetStyle().FontScaleDpi;
    settings.blur = 100;
    require(host.ui().apply_settings(settings), "Could not set maximum blur");
    driver.frames(28, false);
    const auto filtered = host.renderer().capture();
    const double before = texture_detail(raw, panel), after = texture_detail(filtered, panel);
    require(before > 1000 && after / before < 0.75, "Blur did not remove independent high-frequency detail");
    require(same_outside(raw, filtered, panel), "Blur changed pixels outside the panel");
    raw.save(evidence / "blur-off.png");
    filtered.save(evidence / "blur-on.png");
    require(host.renderer().verify_context_restore(host.ui()), "The frame GUI altered the caller's D3D11 pipeline state");
    report << std::format("PASS Gaussian blur reduced measured backdrop detail to {:.1f}%; external pixels unchanged; "
                          "DX11 viewport, topology, RTV, SRV, compute shader and predication preserved.\n",
                          after / before * 100);
    host.set_scene(TestScene::contrast);
    struct Case { float blur, opacity; const char* filename; };
    constexpr Case cases[]{{0, 55, "contrast-blur-00.png"}, {30, 55, "contrast-blur-30.png"},
                           {60, 55, "contrast-blur-60.png"}, {100, 55, "contrast-blur-100.png"},
                           {60, 83, "contrast-opacity-83.png"}};
    Pixels reference;
    double previous_detail = std::numeric_limits<double>::max();
    unsigned foreground_count = 0;
    for (const auto& test : cases) {
        settings.blur = test.blur;
        settings.opacity = test.opacity;
        require(host.ui().apply_settings(settings), "Could not apply the contrast settings");
        driver.frames(28, false);
        const auto pixels = host.renderer().capture();
        const auto detail = texture_detail(pixels, panel);
        if (test.blur == 0) reference = pixels;
        require(same_outside(reference, pixels, panel), "Contrast matrix changed scene pixels outside the window");
        if (test.opacity == 55) {
            require(detail < previous_detail, "Increasing Gaussian strength did not monotonically remove contrast detail");
            previous_detail = detail;
        }
        if (test.blur == 100) {
            const auto x0 = static_cast<unsigned>(panel.x + 167.0f * scale);
            const auto y0 = static_cast<unsigned>(panel.y + 57.0f * scale);
            const auto x1 = x0 + static_cast<unsigned>(110.0f * scale);
            const auto y1 = y0 + static_cast<unsigned>(26.0f * scale);
            for (unsigned y = y0; y < y1; ++y) {
                for (unsigned x = x0; x < x1; ++x) {
                    const auto at = (static_cast<std::size_t>(y) * pixels.width + x) * 4;
                    if (reference.rgba[at] >= 240 && reference.rgba[at + 1] >= 240 &&
                        reference.rgba[at + 2] >= 235 &&
                        std::equal(reference.rgba.data() + at, reference.rgba.data() + at + 3, pixels.rgba.data() + at)) {
                        ++foreground_count;
                    }
                }
            }
        }
        pixels.save(evidence / test.filename);
        report << std::format("  Contrast matrix: blur {:.0f}%, opacity {:.0f}%, edge energy {:.0f}\n", test.blur, test.opacity, detail);
    }
    require(foreground_count > static_cast<unsigned>(40.0f * scale * scale), "Blur affected opaque foreground title pixels");
    host.frame(scene_time + 2.5f, step, false);
    require(!same_outside(reference, host.renderer().capture(), panel), "The contrast scene's moving edge did not move");
    host.set_scene(TestScene::night);
    report << std::format("PASS Contrast reference and five combinations. {} opaque text pixels matched after maximum blur.\n",
                          foreground_count);
    require(host.ui().apply_settings(saved), "Could not restore the blur settings");
    driver.frames(2);
}

void exercise_blur_allocation_failures(Host& host, Driver& driver, std::ostream& report) {
    const auto settings = host.ui().settings();
    auto material = settings;
    material.blur = 0.0f;
    require(host.ui().apply_settings(material), "Could not set the reference material");
    const auto width = host.renderer().width();
    const auto height = host.renderer().height();
    host.set_client_size(width + 1, height);
    driver.frames(3, false);
    require(host.renderer().debug_issues() == 0, "D3D11 diagnostics before the allocation checks");
    const auto live = live_graphics_objects(host.renderer().device());

    struct Fault {
        unsigned fail_at{};
        unsigned attempts{};
    } fault;
    const dx11::FrameDiagnostics diagnostics{
        &fault,
        [](void*, dx11::FrameStage, bool, std::uint64_t) noexcept {},
        [](void*, std::uint64_t) noexcept {},
        [](void* data) noexcept -> long {
            auto& current = *static_cast<Fault*>(data);
            return ++current.attempts == current.fail_at ? E_OUTOFMEMORY : S_OK;
        }};

    require(settings.blur > 0.0f && host.ui().apply_settings(settings), "Could not restore the reference blur");
    // Sample texture/SRV and texture/RTV/SRV for each of the two FP16 surfaces.
    for (unsigned failure = 1; failure <= 8; ++failure) {
        host.set_client_size(width + failure * 2, height);
        fault = {failure, 0};
        host.frame(scene_time, step, false, &diagnostics);
        require(fault.attempts == failure && host.ui().visible() && host.frame_statistics().fullscreen_passes == 1 &&
                host.frame_statistics().frame_copies == 0 && host.frame_statistics().gui_draws > 0,
                "A failed allocation did not keep the material and controls visible");
        fault = {};
        host.frame(scene_time, step, false, &diagnostics);
        require(fault.attempts == 0 && host.frame_statistics().frame_copies == 0,
                "An unchanged frame retried a known failed blur allocation");
        require(host.renderer().debug_issues() == 0, "The allocation fallback left a D3D11 hazard");
        require(live_graphics_objects(host.renderer().device()) == live,
                "The failed allocation retained externally referenced D3D11 objects");
    }

    host.set_client_size(width, height);
    fault = {};
    host.frame(scene_time, step, false, &diagnostics);
    require(fault.attempts == 8 && host.frame_statistics().frame_copies == 1,
            "The compatible resize failed to restore the blur path");
    report << "PASS All eight forced blur resource allocation failures retained the material, released partial "
              "resources and avoided per-frame retries. Resize restored the blur.\n";
}

void exercise_widgets(Host& host, Driver& driver, const std::filesystem::path& evidence, std::ostream& report) {
    using namespace std::string_view_literals;
    auto& ui = host.ui();
    const auto& preview = ui.preview();
    const auto before_preview = ui.settings();
    require(driver.visible("Main") && driver.visible("General"), "Two-level navigation is unavailable");
    driver.click("Main");
    driver.click("General");
    driver.click("Test checkbox", 0.43f);
    require(!preview.checkbox, "Clicking a checkbox's row did not toggle it");
    driver.click("Test checkbox");
    require(preview.checkbox, "Checkbox could not toggle back");
    const auto checkbox = driver.bounds("Test checkbox");
    const float checkbox_y = (checkbox.min.y + checkbox.max.y) * 0.5f;
    driver.move(checkbox.min.x + 60, checkbox_y);
    driver.frames();
    driver.down(checkbox.min.x + 60, checkbox_y);
    driver.frames();
    driver.up(30, 30);
    driver.frames(3);
    require(preview.checkbox, "Checkbox acted on the press position when release occurred outside");
    driver.move(checkbox.min.x + 60, checkbox_y);
    driver.frames();
    driver.down(checkbox.min.x + 60, checkbox_y);
    driver.frames();
    if (GetCapture() == host.window()) ReleaseCapture();
    else SendMessageW(host.window(), WM_CAPTURECHANGED, 0, 0);
    driver.frames(3);
    require(!ImGui::GetIO().MouseDown[0] && ImGui::GetActiveID() == 0 && preview.checkbox,
            "External capture loss left a pressed control");
    driver.click("Test float slider", 0.003f);
    require(preview.test_float == 0.0f, "Float slider did not clamp to its lower endpoint");
    driver.click("Test float slider", 0.997f);
    require(preview.test_float == 100.0f, "Float slider did not clamp to its upper endpoint");
    driver.click("Test float slider", 0.63f);
    require(preview.test_float > 61.0f && preview.test_float < 65.0f, "Float slider pointer and value diverged");
    driver.click("Test integer slider", 0.997f);
    require(preview.test_integer == 12, "Integer slider did not reach its upper endpoint");
    driver.click("Test integer slider", 0.27f);
    require(preview.test_integer == 3, std::format("Integer slider did not snap to the third step (got {})",
                                                  preview.test_integer));
    driver.click("Test button");
    require(preview.actions == 1, "Button press did not update its local state");

    driver.click("Test combo box");
    driver.frames(12);
    require(driver.popup() && driver.visible("Option 4"), "Combo options did not become available");
    host.renderer().capture().save(evidence / "combo.png");
    driver.click("Test checkbox");
    require(!driver.popup() && preview.checkbox, "Closing the combo leaked the outside click to an underlying checkbox");
    driver.click("Test combo box");
    driver.frames(12);
    driver.click("Option 3");
    require(!driver.popup() && preview.selection == 2 && preview.actions == 1,
            "Pointer selection failed or activated a control beneath the combo");
    driver.click("Test combo box");
    driver.frames(12);
    driver.key(VK_ESCAPE);
    require(!driver.popup() && preview.selection == 2, "Escape did not dismiss the combo safely");
    driver.click("Test combo box");
    driver.frames(12);
    driver.key(VK_DOWN);
    driver.key(VK_RETURN);
    require(!driver.popup() && preview.selection == 3, "Keyboard navigation did not select the adjacent option");

    ClipboardFixture clipboard;
    const auto initial = argb(preview.color.base);
    const auto initial_accent = argb(ui.settings().accent.base);
    driver.click("Edit test color");
    driver.frames(16);
    require(driver.popup() && driver.visible("Hexadecimal color"), "Color popup did not expose the HEX editor");
    host.renderer().capture().save(evidence / "color-picker.png");
    driver.click("Hexadecimal color");
    driver.type(L"E62241");
    driver.type(L"0");
    driver.click("Test checkbox");
    require(!driver.popup() && argb(preview.color.base) == initial && preview.checkbox,
            "A malformed seven-digit draft committed its prefix or leaked the dismissal click");
    driver.click("Edit test color");
    driver.frames(16);
    driver.click("Hexadecimal color");
    clipboard.text = "zz#12A4BC9Dxx";
    driver.paste_shortcut();
    require(argb(preview.color.base) == initial, "Keyboard paste sanitized invalid HEX into a different color");
    clipboard.text = "#12A4BC9D";
    driver.paste_shortcut();
    require(argb(preview.color.base) == 0x9D12A4BCu, "Keyboard paste did not retain all valid RGBA components");
    driver.click("Restore previous color");
    driver.click("Hexadecimal color");
    driver.type(L"E6224180");
    require(argb(preview.color.base) == 0x80E62241u, "Typing HEX did not update RGBA with the entered alpha");
    driver.click("Copy");
    require(clipboard.text == "#E6224180", "Copy lost RGBA channel order");
    clipboard.text = "#A0816F44";
    driver.click("Paste");
    require(argb(preview.color.base) == 0x44A0816Fu, "Clipboard paste did not commit the expected color");
    clipboard.text = "broken";
    driver.click("Paste");
    require(argb(preview.color.base) == 0x44A0816Fu, "Malformed clipboard text changed the color");
    driver.click("RGB");
    require(driver.visible("Numeric color channels"), "RGB numeric editor did not appear");
    driver.click("Numeric color channels", 0.12f);
    driver.click("Numeric color channels", 0.12f);
    require(GImGui->TempInputId != 0 && ImGui::GetActiveID() == GImGui->TempInputId,
            "Could not activate text entry for the red channel");
    driver.type(L"2");
    driver.key(VK_RETURN);
    require(preview.color.base.r == 1.0f, "Numeric RGB input escaped the supported SDR range");
    clipboard.text = "#808080FF";
    driver.click("Paste");
    driver.click("HSV");
    require(driver.visible("Numeric color channels"), "HSV numeric editor did not appear");
    driver.click("Numeric color channels", 0.12f);
    driver.click("Numeric color channels", 0.12f);
    require(GImGui->TempInputId != 0 && ImGui::GetActiveID() == GImGui->TempInputId,
            "Could not activate text entry for hue");
    driver.type(L"0.6");
    driver.key(VK_RETURN);
    driver.click("Color field", 0.42f);
    require(preview.color.base.b > preview.color.base.g && preview.color.base.g > preview.color.base.r,
            "The saturation/value picker lost explicitly entered hue on a gray color");
    driver.click("Restore previous color");
    require(argb(preview.color.base) == initial, "Previous-color control did not restore the original color");
    driver.click("Animate this color", 0.30f);
    require(preview.color.animated && !ui.settings().accent.animated, "Per-color animation changed the global accent setting");
    driver.click(14, 18);
    require(!driver.popup(), "Outside click did not dismiss the color picker");
    require(ui.settings() == before_preview, "Preview controls modified the application settings");
    driver.click("Animated RGB");
    const auto hue = argb(ui.accent());
    driver.frames(24);
    require(ui.settings().accent.animated && argb(ui.accent()) != hue && driver.visible("RGB speed"),
            "Global accent did not animate or expose its independent speed");
    host.renderer().capture().save(evidence / "animated-rgb.png");
    driver.click("Animated RGB");
    driver.frames();
    require(!ui.settings().accent.animated && argb(ui.accent()) == initial_accent, "Disabling RGB did not restore static accent");
    for (const auto label : {"Background blur"sv, "Menu opacity"sv, "Animation speed"sv, "Interface scale"sv}) {
        require(driver.visible(label), std::format("Missing live appearance control: {}", label));
    }
    const auto appearance = ui.settings();
    const float initial_width = ui.panel_rect().z - ui.panel_rect().x;
    driver.click("Background blur", 0.41f);
    driver.click("Menu opacity", 0.48f);
    driver.click("Animation speed", 0.75f);
    const auto scale = driver.bounds("Interface scale");
    const float scale_x = std::lerp(scale.min.x, scale.max.x, 0.68f);
    const float scale_y = (scale.min.y + scale.max.y) * 0.5f;
    driver.move(scale_x, scale_y);
    driver.frames();
    driver.down(scale_x, scale_y);
    driver.frames(5);
    require(ui.settings().scale == appearance.scale && ui.panel_rect().z - ui.panel_rect().x == initial_width,
            "The scale slider moved its own track while held");
    driver.up(scale_x, scale_y);
    driver.frames(4);
    require(ui.settings().blur > 38 && ui.settings().blur < 44 &&
            ui.settings().opacity > 74 && ui.settings().opacity < 79 && ui.settings().animation_speed > 1.5f &&
            ui.settings().scale > 1.25f && ui.panel_rect().z - ui.panel_rect().x > initial_width,
            "Appearance controls did not update the settings and rendered layout");

    auto scaled = ui.settings();
    scaled.scale = 0.88f;
    require(ui.apply_settings(scaled), "Could not apply 88% interface scale");
    driver.key(VK_INSERT);
    driver.key(VK_INSERT);
    constexpr unsigned cursor_x = 28, cursor_y = 28;
    driver.move(static_cast<float>(cursor_x), static_cast<float>(cursor_y));
    driver.frames(16, false);
    require(ui.visible(), "Insert did not reopen the scaled menu");
    const auto without_cursor = host.renderer().capture();
    ImGui::GetIO().MouseDrawCursor = true;
    driver.frames(2, false);
    const auto with_cursor = host.renderer().capture();
    ImGui::GetIO().MouseDrawCursor = false;
    unsigned cursor_pixels = 0;
    for (unsigned y = cursor_y; y < cursor_y + 20; ++y) {
        for (unsigned x = cursor_x; x < cursor_x + 15; ++x) {
            const auto pixel = (static_cast<std::size_t>(y) * with_cursor.width + x) * 4;
            if (!std::equal(with_cursor.rgba.data() + pixel, with_cursor.rgba.data() + pixel + 3,
                            without_cursor.rgba.data() + pixel)) ++cursor_pixels;
        }
    }
    require(cursor_pixels >= 20, "Software mouse cursor disappeared below 100% interface scale");

    require(ui.apply_settings(appearance), "Could not restore the appearance settings");
    driver.frames(5);
    report << "PASS Main / General, checkbox, button, combo keyboard/Escape, popup click isolation, two independent colors, "
              "HEX alpha, RGB/HSV, malformed drafts, whole-string shortcut/paste checks, restore, accent animation, "
              "out-of-row release, numeric range, HSV gray-tone continuity and software cursor below 100% scale.\n";
}

void exercise_theme(Host& host, Driver& driver, const std::filesystem::path& evidence, std::ostream& report) {
    auto& ui = host.ui();
    const auto saved = ui.settings();
    auto settings = saved;
    const auto initial_color = argb(ui.preview().color.base);
    constexpr std::array<std::uint32_t, 7> accents{
        0xFFFFA462, 0xFF48D7F0, 0xFFBC83F7, 0xFF79D996, 0xFFF56462, 0xFF689BFF, 0xFFF9F9FF
    };
    for (const auto packed : accents) {
        settings.accent.base = from_argb(packed);
        require(ui.apply_settings(settings), "Could not apply the static accent");
        driver.move(10, 10);
        driver.frames(8);
        const auto panel = ui.panel_rect();
        const auto pixels = host.renderer().capture();
        const auto matches = [&](float x, float y) {
            const auto index = (static_cast<std::size_t>(y) * pixels.width + static_cast<std::size_t>(x)) * 4;
            return std::abs(static_cast<int>(pixels.rgba[index]) - static_cast<int>((packed >> 16u) & 255u)) <= 3 &&
                   std::abs(static_cast<int>(pixels.rgba[index + 1]) - static_cast<int>((packed >> 8u) & 255u)) <= 3 &&
                   std::abs(static_cast<int>(pixels.rgba[index + 2]) - static_cast<int>(packed & 255u)) <= 3;
        };
        require(matches(panel.x + 30, panel.y + 1) && matches((panel.x + panel.z) / 2, panel.y + 1) &&
                matches(panel.z - 30, panel.y + 1),
                std::format("Static accent 0x{:08X} is uneven or not propagated to the frame", packed));
        const auto slider = driver.bounds("Test float slider");
        require(matches(slider.min.x + 20, (slider.min.y + slider.max.y) / 2) &&
                argb(ui.preview().color.base) == initial_color, "Global accent did not match the rail or overwrote a local color");
        if (packed == accents[1]) pixels.save(evidence / "cyan-accent.png");
    }
    require(ui.apply_settings(saved), "Could not restore the accent settings");
    driver.move(15, 15);
    driver.frames(16);
    const auto button = driver.bounds("Test button");
    driver.move((button.min.x + button.max.x) / 2, (button.min.y + button.max.y) / 2);
    driver.frames(40);
    require(ImGui::FindWindowByName("##Tooltip_00") && ImGui::FindWindowByName("##Tooltip_00")->Active,
            "Test button tooltip failed to appear after the hover delay");
    driver.move(15, 15);
    driver.frames(12);
    ClipboardFixture clipboard;
    driver.click("Edit test color");
    driver.frames(16);
    if (ui.preview().color.animated) driver.click("Animate this color");
    driver.key(VK_ESCAPE);
    unsigned alpha = 0;
    int checker[2]{};
    for (const std::string_view hex : {"#3090E000", "#3090E080", "#3090E0FF"}) {
        driver.click("Edit test color");
        driver.frames(16);
        clipboard.text = hex;
        driver.click("Paste");
        driver.key(VK_ESCAPE);
        driver.move(15, 15);
        driver.frames(12);
        const auto box = driver.bounds("Edit test color");
        const auto pixels = host.renderer().capture();
        const auto red = [&](unsigned x) {
            const auto offset = ((static_cast<std::size_t>(box.min.y) + 5) * pixels.width +
                                  static_cast<std::size_t>(box.min.x) + x) * 4;
            return static_cast<int>(pixels.rgba[offset]);
        };
        const int light = red(5), dark = red(16);
        if (alpha == 0) {
            require(light > dark + 15, "The transparent color did not expose the checkerboard");
            checker[0] = light;
            checker[1] = dark;
        } else if (alpha == 1) {
            require(std::abs(light * 2 - checker[0] - 48) <= 2 && std::abs(dark * 2 - checker[1] - 48) <= 2,
                    "50% alpha did not blend the swatch with both checkerboard cells");
        } else {
            require(light == 48 && dark == 48, "Opaque color did not cover the checkerboard");
        }
        ++alpha;
    }
    driver.click("Edit test color");
    driver.frames(16);
    clipboard.text = hex_rgba(from_argb(initial_color));
    driver.click("Paste");
    driver.key(VK_ESCAPE);
    report << "PASS Seven static accents are uniform across the top edge and match slider fill. "
              "Local color remains independent, delayed tooltip appears; alpha 0, 0.5 and 1 blend correctly.\n";
}

void exercise_input_and_layout(Host& host, Driver& driver, const std::filesystem::path& evidence, std::ostream& report) {
    auto& ui = host.ui();
    const auto hwnd = host.window();
    const auto original_panel = ui.panel_rect();
    const auto main_tab = driver.bounds("Main");
    const std::array<ImVec2, 4> empty_points{{
        {original_panel.x + 280, original_panel.y + 5},
        {main_tab.max.x + 40, (main_tab.min.y + main_tab.max.y) * 0.5f},
        {original_panel.x + 60, original_panel.y + 175},
        {original_panel.x + 400, original_panel.y + 55},
    }};
    const auto press = [&](ImVec2 point) {
        driver.move(point.x, point.y);
        driver.frames();
        driver.down(point.x, point.y);
        driver.frames();
    };
    const auto drag = [&](ImVec2 start, ImVec2 end, bool send_move) {
        press(start);
        if (send_move) driver.move(end.x, end.y, MK_LBUTTON);
        driver.up(end.x, end.y);
        driver.frames(3);
    };
    const auto stayed_centered = [&] {
        return ui.panel_rect().x == original_panel.x && ui.panel_rect().y == original_panel.y;
    };
    driver.click(empty_points[1].x, empty_points[1].y);
    require(ui.settings().position_x == 0.5f && ui.settings().position_y == 0.5f && stayed_centered(),
            "A background click without movement changed the saved position");
    for (std::size_t i = 0; i < empty_points.size(); ++i) {
        const auto start = empty_points[i];
        drag(start, start + ImVec2(102, 37), i % 2 == 0);
        require(std::abs(ui.panel_rect().x - original_panel.x - 102) <= 1 &&
                std::abs(ui.panel_rect().y - original_panel.y - 37) <= 1,
                std::format("Dragging blank area {} lost the final pointer position", i));
        driver.key(VK_HOME);
        require(stayed_centered(), "Home did not restore the center after a background drag");
    }

    const auto slider = driver.bounds("Test float slider");
    const float slider_y = (slider.min.y + slider.max.y) * 0.5f;
    drag({slider.min.x, slider_y}, {slider.max.x - 3, slider_y}, true);
    require(ui.preview().test_float > 95 && stayed_centered(), "A slider drag moved the menu or lost its value");
    const bool checked = ui.preview().checkbox;
    for (const auto* label : {"Test checkbox", "Main", "General", "Test combo box", "Close menu"}) {
        const auto item = driver.bounds(label);
        drag((item.min + item.max) * 0.5f, empty_points[1], true);
        require(stayed_centered() && ui.visible() && !driver.popup() && ui.preview().checkbox == checked,
                std::format("A drag starting on {} moved the menu or activated the control", label));
    }

    const auto [from_x, from_y] = empty_points[2];
    driver.move(from_x, from_y);
    driver.frames();
    driver.down(from_x, from_y);
    driver.frames(2);
    driver.move(from_x + 900, from_y + 650, MK_LBUTTON);
    driver.frames(2);
    require(ui.settings().position_x == 1.0f && ui.settings().position_y == 1.0f,
            "Dragging did not clamp the menu inside the work area");
    SendMessageW(hwnd, WM_KILLFOCUS, 0, 0);
    driver.frames();
    require(GetCapture() != hwnd && !ImGui::GetIO().MouseDown[0] && ImGui::GetActiveID() == 0,
            "Focus loss left captured mouse input or an active drag");
    SendMessageW(hwnd, WM_SETFOCUS, 0, 0);
    driver.key(VK_HOME);
    require(ui.settings().position_x == 0.5f && ui.settings().position_y == 0.5f, "Home did not center the menu");

    driver.click("Edit accent color");
    driver.frames(12);
    require(driver.popup(), "Accent popup did not open before mouse close");
    const auto close = driver.bounds("Close menu");
    driver.move((close.min.x + close.max.x) * 0.5f, (close.min.y + close.max.y) * 0.5f);
    driver.frames(24);
    host.renderer().capture().save(evidence / "close-hover.png");
    driver.click("Close menu");
    driver.frames(13);
    require(!ui.visible() && !ui.needs_blur() && !driver.popup() && GetCapture() != hwnd,
            "The close button left the menu, popup, mouse capture or blur active");
    driver.key(VK_INSERT);
    driver.frames(12);
    require(ui.visible() && stayed_centered(), "Insert could not reopen the menu after a mouse close");

    driver.click("Edit accent color");
    driver.frames(12);
    require(driver.popup(), "Accent popup did not open");
    driver.unmodified_key_message(WM_KEYDOWN, VK_INSERT, 1);
    driver.frames();
    for (int repeat = 0; repeat < 20; ++repeat) {
        driver.unmodified_key_message(WM_KEYDOWN, VK_INSERT, 1 | (1LL << 30));
    }
    driver.frames(13);
    require(!ui.visible() && !ui.needs_blur() && !driver.popup() && GetCapture() != hwnd,
            "Held Insert repeated, retained a popup/capture, or kept the GPU blur active");
    driver.unmodified_key_message(WM_KEYUP, VK_INSERT, 1 | (1LL << 30) | (1LL << 31));
    driver.key(VK_INSERT);
    driver.frames(12);
    require(ui.visible() && ui.visibility() == 1.0f, "Insert could not reopen menu after cancellation");

    constexpr std::array<std::pair<unsigned, unsigned>, 4> sizes{{
        {1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}
    }};
    for (const auto& [width, height] : sizes) {
        host.set_client_size(width, height);
        driver.frames(3);
        const auto panel = ui.panel_rect();
        require(host.renderer().width() == width && host.renderer().height() == height &&
                panel.x >= 1 && panel.y >= 1 && panel.z < static_cast<float>(width) && panel.w < static_cast<float>(height),
                std::format("GUI and swap chain did not fit {}x{} (actual {}x{})", width, height,
                            host.renderer().width(), host.renderer().height()));
    }
    host.set_client_size(1280, 720);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    require(GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE,
            "Could not measure the host monitor bounds");
    host.toggle_display_mode();
    driver.frames(3);
    require((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) == 0 &&
            host.renderer().width() == static_cast<unsigned>(monitor.rcMonitor.right - monitor.rcMonitor.left) &&
            host.renderer().height() == static_cast<unsigned>(monitor.rcMonitor.bottom - monitor.rcMonitor.top),
            "Borderless mode did not apply");
    host.toggle_display_mode();
    driver.frames(3);
    require((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) == WS_CAPTION &&
            host.renderer().width() == 1280 && host.renderer().height() == 720,
            "Windowed mode did not restore the previous client size");
    host.set_client_size(1280, 720);
    driver.frames(4);
    const auto standard_dpi = ui.panel_rect();
    driver.dpi(144);
    require(ui.panel_rect().z - ui.panel_rect().x == standard_dpi.z - standard_dpi.x &&
            ui.panel_rect().w - ui.panel_rect().y == standard_dpi.w - standard_dpi.y,
            "Windows DPI changed the scale at fixed buffer dimensions");
    host.set_client_size(435, 320);
    driver.frames(4);
    const auto panel = ui.panel_rect();
    require(ImGui::GetStyle().FontScaleDpi == gui::minimum_adaptive_scale && !driver.visible("Interface scale"),
            "Compact layout did not retain the font floor or require scrolling");
    driver.wheel(panel.z - 83, panel.w - 65, -WHEEL_DELTA * 5);
    require(driver.visible("Interface scale"), "Wheel could not reach the bottom of the compact settings");
    host.renderer().capture().save(evidence / "compact-scroll.png");
    driver.click("Edit accent color");
    driver.frames(14);
    require(driver.popup(), "Color popup did not open in constrained viewport after scrolling");
    const auto* popup = GImGui->OpenPopupStack.back().Window;
    require(popup && popup->Pos.x >= 0 && popup->Pos.y >= 0 &&
            popup->Pos.x + popup->Size.x <= 435 && popup->Pos.y + popup->Size.y <= 320,
            "Color picker exceeded the constrained client view");
    driver.key(VK_ESCAPE);
    driver.dpi(192);
    require(ui.panel_rect().w <= 320.0f && ui.panel_rect().z <= 435.0f, "Panel clipped at 200% DPI");
    driver.dpi(96);
    host.set_client_size(435, 215);
    auto settings = ui.settings();
    settings.scale = 1.50f;
    require(ui.apply_settings(settings), "Could not apply 150% interface scale");
    driver.frames(8);
    const auto reduced = ui.panel_rect();
    driver.wheel(reduced.x + 240, reduced.y + 145, WHEEL_DELTA * 10);
    driver.click("Test combo box");
    driver.frames(14);
    require(driver.popup(), "Combo failed to open at constrained height");
    const auto combo = driver.bounds("Test combo box");
    driver.wheel(combo.min.x - 12, reduced.w - 64, -WHEEL_DELTA * 12);
    require(!driver.visible("Test combo box") && !driver.popup() && driver.visible("Interface scale"),
            std::format("Clipped combo: anchor {}, popup {}, scale {}",
                driver.visible("Test combo box"), driver.popup(), driver.visible("Interface scale")));
    host.renderer().capture().save(evidence / "limited-height.png");
    settings.scale = 1.0f;
    require(ui.apply_settings(settings), "Could not restore 100% interface scale");
    SendMessageW(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
    require(host.minimized(), "Win32 minimize notification was ignored");
    driver.frames();
    host.set_client_size(1279, 799);
    require(!host.minimized(), "Window resize did not leave the minimized state");
    host.set_client_size(1280, 800);
    driver.frames(3);
    const auto initial_panel = ui.panel_rect();
    const auto test_color = driver.bounds("Edit test color");
    for (const auto [x, y] : {std::pair{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}}) {
        settings.position_x = x;
        settings.position_y = y;
        require(ui.apply_settings(settings), "Could not move the menu to a viewport corner");
        driver.frames(5);
        require(driver.visible("Edit test color"), "Color picker anchor could not reach a corner");
        driver.click("Edit test color");
        driver.frames(12);
        require(driver.popup(), "Color picker did not open at a viewport corner");
        const auto* corner_popup = GImGui->OpenPopupStack.back().Window;
        require(corner_popup && corner_popup->Pos.x >= 0 && corner_popup->Pos.y >= 0 &&
                corner_popup->Pos.x + corner_popup->Size.x <= 1280 && corner_popup->Pos.y + corner_popup->Size.y <= 800,
                "A corner-anchored color picker overran the viewport");
        driver.key(VK_ESCAPE);
    }
    ui.center();
    driver.frames(5);
    require(ui.panel_rect().x == initial_panel.x && ui.panel_rect().y == initial_panel.y &&
            driver.bounds("Edit test color").min.x == test_color.min.x,
            "Moving or scaling introduced accumulated layout drift");
    const int selection = ui.preview().selection;
    require(host.renderer().debug_issues() == 0, "D3D11 diagnostics reported a hazard before device recreation");
    host.recreate_graphics();
    driver.frames(4);
    const auto retained = host.retired_device_objects();
    require(!retained || *retained == 0, "The retired D3D11 device retained application graphics objects");
    require(ui.preview().selection == selection && ui.needs_blur(), "Recreated graphics did not preserve model or blur");
    require(host.renderer().verify_context_restore(ui), "Recreated graphics lost blur support or context isolation");
    report << "PASS Empty header, sidebar and content drags with batched or release-only final movement, widget isolation, "
              "drag clamp, Home, focus/capture-loss cancellation, mouse close with a popup open, Insert to reopen, held Insert, "
              "1280x720 / 1920x1080 / 2560x1440 / 3840x2160 swap-chain sizes, synthetic 150%/200% DPI, "
              "scrolling, clipped popup dismissal, corner bounds, minimize/restore notifications, borderless round trip "
              "and explicit device recreation.\n";
    if (retained) report << "PASS Debug-layer live-object inspection found zero externally retained resources on the retired device.\n";
    else report << "SKIP Debug-layer live-object inspection unavailable.\n";
}

void exercise_repetition(Host& host, Driver& driver, std::ostream& report) {
    auto& ui = host.ui();
    constexpr unsigned iterations = 126;
    for (unsigned round = 0; round < iterations; ++round) {
        driver.key(VK_INSERT);
        require(ui.visible() == ((round & 1u) != 0), "One of the repeated native key presses was lost");
        if (round % 21 == 0) {
            host.set_client_size(900 + 29 * (round % 17), 580 + 21 * (round % 11));
            driver.frames(2);
        }
    }
    host.set_client_size(1280, 800);
    driver.move(10, 10);
    driver.frames(16);
    require(ui.visible() && ui.visibility() == 1.0f && ui.animation_tracks() < 140 && GetCapture() != host.window(),
            "Repeated toggles or resizes left inconsistent state");
    report << std::format("PASS {} native toggles during six varied resizes, {} live animation tracks at finish.\n",
                          iterations, ui.animation_tracks());
}

void exercise_settings_contract(Host& host, Driver& driver, std::ostream& report) {
    static_assert(std::is_same_v<decltype(std::declval<gui::Gui&>().settings()), const Settings&>);
    auto& ui = host.ui();
    const auto saved = ui.settings();
    driver.click("Background blur", 0.37f);
    const auto committed = ui.settings();
    require(committed.blur != saved.blur, "Live blur did not update the settings");

    const auto scale = driver.bounds("Interface scale");
    const float x = std::lerp(scale.min.x, scale.max.x, 0.71f);
    const float y = (scale.min.y + scale.max.y) * 0.5f;
    driver.move(x, y);
    driver.frames();
    driver.down(x, y);
    driver.frames(3);
    require(ImGui::GetActiveID() && ui.settings() == committed, "Held scale changed the configuration");

    auto invalid = committed;
    invalid.blur = 91.0f;
    invalid.scale = std::numeric_limits<float>::quiet_NaN();
    require(!ui.apply_settings(invalid) && ui.settings() == committed, "Invalid configuration changed live settings");
    driver.frames();
    require(ImGui::GetActiveID() && ImGui::GetIO().MouseDown[0], "Invalid configuration interrupted the active edit");

    const HWND window = host.window();
    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    driver.up(x, y);
    driver.frames(3);
    require(ui.settings() == committed && ImGui::GetActiveID() == 0 && !ImGui::GetIO().MouseDown[0] &&
            GetCapture() != window, "Focus loss committed pending scale, lost live blur or retained input capture");
    SendMessageW(window, WM_SETFOCUS, 0, 0);
    driver.up(x, y);
    driver.frames();
    require(ui.settings() == committed, "A late release applied the canceled draft");
    driver.click("Interface scale", 0.67f);
    require(ui.settings().scale > committed.scale && ui.settings().blur == committed.blur,
            "A new scale edit could not commit on release after focus returned");

    const auto before_color_edit = ui.settings();
    driver.click("Edit accent color");
    driver.frames(12);
    driver.click("Hexadecimal color");
    driver.type(L"086");
    require(driver.popup() && ImGui::GetActiveID() && ui.settings() == before_color_edit,
            "A partial HEX entry unexpectedly modified the settings");
    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    driver.frames();
    require(!driver.popup() && ImGui::GetActiveID() == 0 && ui.settings() == before_color_edit,
            "Focus loss retained the color editor or changed the committed color");
    SendMessageW(window, WM_SETFOCUS, 0, 0);
    driver.frames();
    require(ui.apply_settings(saved), "Could not restore the settings after the focus checks");
    driver.frames(20);
    report << "PASS Validated configuration rejects mixed invalid fields atomically. Focus loss cancels scale and HEX drafts, "
              "keeps live edits and allows a new release to commit after focus returns.\n";
}

void exercise_frame_rate(Host& host, Driver& driver, FrameRateFixture& source,
                         const std::filesystem::path& evidence, std::ostream& report) {
    using namespace std::chrono_literals;
    const auto shows = [&](std::string_view expected) {
        ImGuiContextHook capture{};
        capture.Type = ImGuiContextHookType_NewFramePost;
        capture.Callback = [](ImGuiContext* context, ImGuiContextHook*) {
            ImGui::LogToBuffer();
            // Keep the buffer after ImGui closes the implicit fallback window.
            context->LogWindow = nullptr;
        };
        const auto hook = ImGui::AddContextHook(GImGui, &capture);
        driver.frames();
        ImGui::RemoveContextHook(GImGui, hook);
        const std::string_view text(GImGui->LogBuffer.c_str());
        const bool matched = text.ends_with(expected) && (text.size() == expected.size() ||
            std::string_view(" \r\n").contains(text[text.size() - expected.size() - 1]));
        ImGui::LogFinish();
        return matched;
    };
    const auto publish = [&](unsigned intervals) {
        source.data = features::FrameRateSample{intervals, 500ms, features::FrameRateClock::now()};
    };

    driver.click("Statistics");
    require(shows("Waiting for frame data"), "Statistics did not show the initial waiting state");
    host.renderer().capture().save(evidence / "statistics-waiting.png");
    publish(30);
    require(shows("60 FPS"), "Statistics did not display the expected 60 FPS");
    host.renderer().capture().save(evidence / "statistics-60-fps.png");

    source.data = features::FrameRateSample{1, 4s, features::FrameRateClock::now()};
    require(shows("<1 FPS"), "A positive low frame rate was rounded to zero");

    source.data = features::FrameRateStatus::unavailable;
    require(shows("Frame data unavailable"), "Statistics kept a value when the source became unavailable");
    host.renderer().capture().save(evidence / "statistics-unavailable.png");

    source.data = features::FrameRateSample{30, 500ms, features::FrameRateClock::now() - 3s};
    require(shows("Frame data is stale"), "Statistics did not distinguish stale data from other states");
    host.renderer().capture().save(evidence / "statistics-stale.png");

    source.fail_on_read = true;
    require(shows("Could not read frame data"), "A source exception did not produce a visible error state");
    host.renderer().capture().save(evidence / "statistics-error.png");
    driver.click("General");
    const bool checked = host.ui().preview().checkbox;
    driver.click("Test checkbox");
    require(host.ui().preview().checkbox != checked && driver.visible("Background blur"),
            "A failing Statistics source disabled another page");
    driver.click("Test checkbox");
    driver.click("Statistics");
    require(shows("Could not read frame data"), "Returning to Statistics hid the ongoing source error");

    driver.key(VK_INSERT);
    require(!host.ui().visible(), "Insert did not close the Statistics page");
    source.fail_on_read = false;
    publish(60);
    driver.key(VK_INSERT);
    require(host.ui().visible() && shows("120 FPS"),
            "Reopening Statistics did not read the sample provided while closed");
    source.data = features::FrameRateStatus::waiting;
    require(shows("Waiting for frame data"), "Statistics retained the value of a previous session");
    driver.click("General");
    require(driver.visible("Background blur"), "Statistics did not return to General");
    driver.move(10, 10);
    driver.frames(16);
    report << "PASS Statistics displays Waiting, Available, Unavailable, Stale and Error. "
              "General remains interactive when the source throws. Statistics recovers with fresh data published while closed.\n";
}

void exercise_context_recovery(Host& host, Driver& driver, const std::filesystem::path& evidence,
                               std::ostream& report) {
    auto& ui = host.ui();
    const auto saved = ui.settings();
    auto settings = saved;
    settings.accent = {rgb8(92, 198, 223)};
    settings.blur = 42.0f;
    settings.opacity = 77.0f;
    settings.animation_speed = 1.25f;
    settings.position_x = 0.62f;
    settings.position_y = 0.38f;
    settings.menu_key = VK_F9;
    require(ui.apply_settings(settings), "Could not apply the recovery fixture");
    driver.frames(16);
    driver.click("Test checkbox");
    driver.click("Test button");
    const auto preview = ui.preview();

    const auto recreate = [&] {
        require(host.renderer().debug_issues() == 0, "D3D11 reported a problem before context recovery");
        host.recreate_graphics(/*recreate_context=*/true);
        require(ImGui::GetFrameCount() == 0 && !driver.popup(), "ImGui context or popup survived recovery");
        const auto retained = host.retired_device_objects();
        require(!retained || *retained == 0, "Context recovery left resources on the retired device");
        const auto& current = ui.preview();
        require(ui.visible() && ui.settings() == settings && current.checkbox == preview.checkbox &&
                current.test_float == preview.test_float && current.test_integer == preview.test_integer &&
                current.color == preview.color && current.selection == preview.selection &&
                current.actions == preview.actions, "Context recovery lost GUI state or committed settings");
        SendMessageW(host.window(), WM_SETFOCUS, 0, 0);
    };
    const auto check_style = [&](unsigned dpi) {
        const auto display = ImGui::GetIO().DisplaySize;
        const float scale = gui::adaptive_scale({display.x, display.y}, settings.scale);
        const auto& style = ImGui::GetStyle();
        require(style.FontSizeBase == 15.0f && style.FontScaleDpi == scale &&
                style.WindowPadding.x == std::floor(10.0f * scale) &&
                style.ItemSpacing.y == std::floor(5.0f * scale) &&
                style.PopupRounding == std::floor(9.0f * scale) &&
                style.ScrollbarSize == std::floor(7.0f * scale) &&
                style.WindowMinSize.x >= 1.0f && style.WindowMinSize.y >= 1.0f,
                std::format("Theme style was lost or accumulated at UI scale {:.2f}, DPI {}", settings.scale, dpi));
        const auto& io = ImGui::GetIO();
        const auto& atlas = *io.Fonts;
        require(atlas.Fonts.Size == 2 && io.FontDefault == atlas.Fonts[0] &&
                atlas.Fonts[0]->OwnerAtlas == &atlas && atlas.Fonts[1]->OwnerAtlas == &atlas &&
                atlas.TexData && atlas.TexData->Status == ImTextureStatus_OK &&
                atlas.TexData->GetTexID() != ImTextureID_Invalid,
                "The current ImGui context did not load both bundled fonts and upload their atlas");
        dx11::ComPtr<ID3D11Device> atlas_device;
        // The DX11 backend publishes an ID3D11ShaderResourceView as the texture ID.
        reinterpret_cast<ID3D11ShaderResourceView*>(atlas.TexData->GetTexID())->GetDevice(&atlas_device);
        require(atlas_device.Get() == &host.renderer().device(), "The font texture belongs to a retired device");
    };
    const auto settle = [&] {
        driver.move(10, 10);
        driver.frames(24);
    };
    const auto capture = [&](Bounds combo, unsigned dpi) {
        settle();
        require(!driver.popup(), "A popup was still open before the recovery click");
        check_style(dpi);
        const auto bounds = driver.bounds("Test combo box");
        require(bounds.min == combo.min && bounds.max == combo.max,
                "Context recovery or a DPI round trip moved the combo box");
        auto menu = host.renderer().capture();
        driver.click((combo.min.x + combo.max.x) * 0.5f, combo.min.y + 2.0f);
        require(driver.popup(), "A click at the original combo bounds missed after context recovery");
        settle();
        return std::array{std::move(menu), host.renderer().capture()};
    };
    constexpr std::array labels{"menu", "popup"};
    const auto same_frames = [&](const std::array<Pixels, labels.size()>& before,
                                 const std::array<Pixels, labels.size()>& after, unsigned dpi) {
        for (auto [label, expected, actual] : std::views::zip(labels, before, after)) {
            if (expected.rgba == actual.rgba) continue;
            expected.save(evidence / std::format("recovery-{}-expected.png", label));
            actual.save(evidence / std::format("recovery-{}-actual.png", label));
            throw std::runtime_error(std::format("Recovery {} pixels differ at UI scale {:.2f}, DPI {}", label,
                                                 settings.scale, dpi));
        }
    };

    for (const float scale : {1.0f, 0.85f, 1.5f}) {
        settings.scale = scale;
        require(ui.apply_settings(settings), "Could not set the interface scale for context recovery");
        // Start the reference with the same glyph-loading sequence as the recovered context.
        recreate();
        driver.dpi(96);
        const auto combo = driver.bounds("Test combo box");
        const auto baseline = capture(combo, 96);
        for (int repeat = 0; repeat < 2; ++repeat) {
            recreate();
            same_frames(baseline, capture(combo, 96), 96);
        }
        driver.click(10, 10);
        driver.dpi(120);
        check_style(120);
        const auto high_dpi_combo = driver.bounds("Test combo box");
        recreate();
        const auto high_dpi = capture(high_dpi_combo, 120);
        recreate();
        same_frames(high_dpi, capture(high_dpi_combo, 120), 120);
        driver.click(10, 10);
        driver.dpi(96);
        capture(combo, 96);
        baseline[1].save(evidence / std::format("context-recovery-{}.png", std::lround(scale * 100)));
        driver.click(10, 10);
    }

    for (const auto [height, dpi] : {std::pair{280u, 96u}, {320u, 120u}}) {
        host.set_client_size(435, height);
        driver.dpi(dpi);
        settle();
        const auto panel = ui.panel_rect();
        driver.wheel(panel.z - 83, panel.w - 65, WHEEL_DELTA * 12);
        require(!driver.visible("Interface scale"), "The recovery scroll fixture did not start above the lower settings");
        driver.wheel(panel.z - 83, panel.w - 65, -WHEEL_DELTA * 12);
        require(driver.visible("Interface scale"), std::format("Could not scroll to the lower settings at DPI {}", dpi));
        const auto scrolled = driver.bounds("Interface scale");
        recreate();
        settle();
        require(driver.visible("Interface scale"), "Context recovery reset the content scroll");
        const auto restored = driver.bounds("Interface scale");
        require(restored.min == scrolled.min && restored.max == scrolled.max,
                std::format("Context recovery moved the scrolled settings at DPI {}", dpi));
    }

    host.set_client_size(1280, 800);
    driver.dpi(96);
    settings.scale = 1.0f;
    require(ui.apply_settings(settings), "Could not prepare a scale edit before context recovery");
    settle();
    const auto edit = driver.bounds("Interface scale");
    const float x = std::lerp(edit.min.x, edit.max.x, 0.67f), y = (edit.min.y + edit.max.y) * 0.5f;
    driver.move(x, y);
    driver.frames();
    driver.down(x, y);
    driver.frames(3);
    require(ImGui::GetActiveID() && ui.settings() == settings, "The scale fixture did not hold an uncommitted edit");
    recreate();
    driver.up(x, y);
    settle();
    require(ui.settings() == settings && ImGui::GetActiveID() == 0 && !ImGui::GetIO().MouseDown[0] &&
            GetCapture() != host.window(), "A late release after context recovery applied a draft or kept capture");

    driver.click("Statistics");
    require(!driver.visible("Test checkbox"), "Could not select Statistics before context recovery");
    recreate();
    settle();
    require(driver.visible("Statistics") && !driver.visible("Test checkbox"), "Context recovery reset the selected page");
    driver.key(VK_F9);
    require(!ui.visible(), "The restored menu hotkey could not close the menu");
    driver.key(VK_F9);
    require(ui.visible() && !driver.visible("Test checkbox"), "The restored menu hotkey lost the selected page");
    driver.click("General");
    require(driver.visible("Test checkbox") && ui.apply_settings(saved), "Could not restore the settings after context recovery");
    settle();
    report << "PASS Nineteen ImGui context and DX11 device recreations at 85%, 100%, 150% interface scale and synthetic 96/120 DPI. "
              "Pixel-identical menu and popup, unchanged click positions, new font atlases, preserved settings, navigation and scroll, "
              "and cancellation of an unfinished scale edit.\n";
}

void capture_motion(Host& host, Driver& driver, const std::filesystem::path& evidence, std::ostream& report) {
    const auto clips = evidence / "frames";
    std::filesystem::create_directories(clips);
    auto settings = host.ui().settings();
    settings.accent.animated = true;
    settings.accent.rate = 0.44f;
    require(host.ui().apply_settings(settings), "Could not configure motion capture");
    for (int frame = 0; frame < 135; ++frame) {
        if (frame == 20 || frame == 38) host.ui().toggle();
        if (frame == 66) driver.click("Test combo box");
        if (frame == 91) driver.key(VK_ESCAPE);
        if (frame == 104) driver.click("Edit test color");
        host.frame(scene_time + static_cast<float>(frame) / 30.0f, 1.0f / 30.0f, true);
        host.renderer().capture().save(clips / std::format("{:03}.png", frame));
    }
    host.ui().cancel_input();
    settings.accent = Settings{}.accent;
    require(host.ui().apply_settings(settings), "Could not restore the static accent");
    driver.frames(16);
    report << "Captured 135 real DX11 frames at a 30 Hz simulation step for the animation clip.\n";
}

} // namespace

features::FrameRateSnapshot FrameRateFixture::snapshot() const {
    if (fail_on_read) throw std::runtime_error("Verification frame-rate source failed");
    return data;
}

void verify(Host& host, const std::filesystem::path& evidence, Log& log, VerificationOptions options,
            FrameRateFixture& frame_rate_source) {
    std::ofstream report(evidence / "verification.txt", std::ios::trunc);
    require(report.good(), "Could not open verification report");
    report << "Build " << NFS_GUI_VERSION << ", adapter " << host.renderer().adapter()
           << ", D3D11 debug layer " << (host.renderer().debug_layer() ? "enabled" : "unavailable") << '\n';
    Driver driver(host);
    driver.frames(20);
    require(host.ui().visible() && host.ui().visibility() == 1.0f, "Initial menu failed to reach its open state");
    host.renderer().capture().save(evidence / "main-general.png");
    if (options.fallback) {
        require(host.ui().settings().blur > 0 && host.frame_statistics().fullscreen_passes == 1 &&
                host.frame_statistics().frame_copies == 0 &&
                host.frame_statistics().gui_draws > 0, "Fallback did not retain the visible UI without blur passes");
        check_hr(host.renderer().present(), "Present fallback frame");
        require(host.renderer().debug_issues() == 0, "D3D11 reported a fallback warning");
        report << "PASS Explicit material fallback. The menu rendered with configured blur above zero, one scene pass and no copy.\n";
        return;
    }
    exercise_slider_geometry(host, driver, evidence, report);
    exercise_blur(host, driver, evidence, report);
    exercise_blur_allocation_failures(host, driver, report);
    exercise_widgets(host, driver, evidence, report);
    exercise_theme(host, driver, evidence, report);
    exercise_input_and_layout(host, driver, evidence, report);
    exercise_repetition(host, driver, report);
    require(host.renderer().debug_issues() == 0, "D3D11 reported warnings, errors or resource binding conflicts");
    if (options.record) capture_motion(host, driver, evidence, report);
    exercise_settings_contract(host, driver, report);
    exercise_frame_rate(host, driver, frame_rate_source, evidence, report);
    exercise_context_recovery(host, driver, evidence, report);
    host.ui().watch({});
    benchmark(host, report);
    if (options.soak_seconds != 0) soak(host, options.soak_seconds, report);
    require(host.renderer().debug_issues() == 0, "D3D11 reported warnings during the timing run");
    check_hr(host.renderer().present(), "Present the final verification frame");
    report << "\nPASS Final DXGI Present and clean D3D11 diagnostics when available.\n";
    require(report.good(), "Verification report could not be written");
    log.info("Verification finished successfully");
}

void verify_scaling(Host& host, const std::filesystem::path& evidence) {
    std::ofstream report(evidence / "verification.txt", std::ios::trunc);
    std::ofstream samples(evidence / "atlas.csv", std::ios::trunc);
    require(report.good() && samples.good(), "Could not open adaptive scaling reports");
    samples << "cycle,width,height,preference,atlas_cpu_bytes,atlas_gpu_bytes\n";
    Driver driver(host);
    auto& ui = host.ui();
    auto settings = ui.settings();
    settings.scale = 0.85f;
    require(ui.apply_settings(settings), "Could not set 85% interface scale");
    for (const auto& fixture : {std::tuple{1280u, 720u, 0.68f, "720p-85.png"},
                                 {435u, 320u, 0.64f, "compact-064.png"}}) {
        const auto [width, height, scale, name] = fixture;
        host.set_client_size(width, height);
        driver.move(0, 0);
        driver.frames(24);
        require(std::abs(ImGui::GetStyle().FontScaleDpi - scale) < 0.0001f &&
                driver.visible("Test checkbox") && driver.visible("Edit test color"),
                "The minimum font and core controls were not drawn at the expected scale");
        host.renderer().capture().save(evidence / name);
        const auto checkbox = ui.preview().checkbox;
        driver.click("Test checkbox");
        require(checkbox != ui.preview().checkbox, "A click missed in the small viewport");
        driver.click("Edit test color");
        driver.frames(16);
        require(driver.popup(), "Could not open the color editor at the smallest scale");
        const auto* popup = GImGui->OpenPopupStack.back().Window;
        require(popup && popup->Pos.x >= 0.0f && popup->Pos.y >= 0.0f &&
                popup->Pos.x + popup->Size.x <= static_cast<float>(width) &&
                popup->Pos.y + popup->Size.y <= static_cast<float>(height),
                "The color editor exceeded the visible viewport");
        host.renderer().capture().save(evidence / std::format("picker-{}", name));
        driver.key(VK_ESCAPE);
    }

    constexpr std::array<std::pair<unsigned, unsigned>, 7> sizes{{
        {1280u, 720u}, {1280u, 1024u}, {1920u, 1080u}, {2560u, 1440u},
        {3440u, 1440u}, {3840u, 2160u}, {5120u, 2880u},
    }};
    const auto atlas_bytes = [] {
        const auto& atlas = *ImGui::GetIO().Fonts;
        std::uint64_t cpu{}, gpu{};
        for (const auto* texture : atlas.TexList) {
            if (texture->Pixels) cpu += static_cast<std::uint64_t>(texture->GetSizeInBytes());
            if (texture->GetTexID() == ImTextureID_Invalid) continue;
            const auto view = reinterpret_cast<ID3D11ShaderResourceView*>(texture->GetTexID());
            dx11::ComPtr<ID3D11Resource> resource;
            dx11::ComPtr<ID3D11Texture2D> image;
            view->GetResource(&resource);
            check_hr(resource.As(&image), "Measure the DX11 font atlas");
            D3D11_TEXTURE2D_DESC desc{};
            image->GetDesc(&desc);
            require(desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM, "Unexpected font atlas format in the DX11 backend");
            gpu += 4ull * desc.Width * desc.Height;
        }
        return std::pair{cpu, gpu};
    };
    settings.blur = 0.0f;
    std::pair<std::uint64_t, std::uint64_t> last{};
    std::uint64_t peak_cpu{}, peak_gpu{};
    for (unsigned cycle = 0; cycle < 3; ++cycle) {
        for (const auto [width, height] : sizes) {
            host.set_client_size(width, height);
            for (const unsigned dpi : {96u, 120u, 144u, 192u}) {
                driver.dpi(dpi);
                for (const float preference : {0.85f, 0.93f, 1.0f, 1.07f, 1.16f, 1.27f, 1.39f, 1.5f}) {
                    settings.scale = preference;
                    require(ui.apply_settings(settings), "Could not apply a scaling sweep configuration");
                    driver.frames(2);
                    const auto panel = ui.panel_rect();
                    require(host.renderer().width() == width && host.renderer().height() == height &&
                            panel.x >= 0.0f && panel.y >= 0.0f &&
                            panel.z <= static_cast<float>(width) && panel.w <= static_cast<float>(height) &&
                            ui.settings() == settings,
                            "A resolution, DPI or preference combination exceeded the frame or changed settings");
                    const auto [cpu, gpu] = atlas_bytes();
                    peak_cpu = std::max(peak_cpu, cpu);
                    peak_gpu = std::max(peak_gpu, gpu);
                    samples << std::format("{},{},{},{:.2f},{},{}\n", cycle, width, height, preference, cpu, gpu);
                }
            }
        }
        const auto bytes = atlas_bytes();
        if (cycle != 0) require(bytes == last, "The same scale and resolution sequence grew the font atlas after warmup");
        last = bytes;
    }
    report << std::format("Font pixel storage peak: CPU {} bytes, GPU {} bytes. "
                          "Includes coexisting atlas textures when observed.\n", peak_cpu, peak_gpu);
    require(peak_cpu > 0 && peak_gpu > 0 && peak_cpu <= 16ull * 1024 * 1024 && peak_gpu <= 16ull * 1024 * 1024,
            "The font atlas exceeded the memory budget");

    host.set_scene(TestScene::contrast);
    settings.scale = 1.0f;
    for (const auto [width, height] : {std::pair{1280u, 720u}, {1920u, 1080u}, {3840u, 2160u}, {5120u, 2880u}}) {
        host.set_client_size(width, height);
        for (const float blur : {0.0f, 60.0f}) {
            settings.blur = blur;
            require(ui.apply_settings(settings), "Could not apply the blur fixture");
            driver.frames(4, false);
            const auto panel = ui.panel_rect();
            const auto name = std::format("blur-{}-{}", height, static_cast<int>(blur));
            host.renderer().capture().save(evidence / (name + ".png"));
            report << std::format("{} panel {:.2f},{:.2f} {:.2f},{:.2f}\n", name, panel.x, panel.y, panel.z, panel.w);
        }
    }
    host.set_client_size(3840, 2160);
    settings.scale = 1.5f;
    settings.opacity = 55.0f;
    require(ui.apply_settings(settings), "Could not apply the large translucent material fixture");
    driver.frames(24);
    host.renderer().capture().save(evidence / "4k-150-material.png");
    require(host.renderer().debug_issues() == 0, "DX11 reported warnings in the scaling sweep");
    report << "PASS Small text and pointer fixtures, 672 adaptive combinations, steady atlas capacity, and blur captures.\n";
}

} // namespace nfs::host
