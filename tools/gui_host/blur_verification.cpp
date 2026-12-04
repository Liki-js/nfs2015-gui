#include "host.hpp"

#include <d3d11sdklayers.h>
#include <imgui_impl_dx11.h>

#include <array>
#include <cmath>
#include <format>
#include <fstream>

namespace nfs::host {
namespace {

constexpr float step = 1.0f / 60.0f;
constexpr float scene_time = 5.0f;

void require(bool passed, std::string_view message) {
    if (!passed) throw std::runtime_error(std::string(message));
}

struct Trace {
    std::uint64_t copied{}, downsampled{}, bytes{};
    unsigned allocations{}, textures{};

    [[nodiscard]] dx11::FrameDiagnostics observe(bool full = false) noexcept {
        return {this, [](void* data, dx11::FrameStage stage, bool begin, std::uint64_t pixels) noexcept {
            if (!begin) return;
            auto& current = *static_cast<Trace*>(data);
            if (stage == dx11::FrameStage::copy) current.copied = pixels;
            if (stage == dx11::FrameStage::downsample) current.downsampled = pixels;
        }, [](void* data, std::uint64_t size) noexcept {
            auto& current = *static_cast<Trace*>(data);
            ++current.textures;
            current.bytes += size;
        }, [](void* data) noexcept -> long {
            ++static_cast<Trace*>(data)->allocations;
            return S_OK;
        }, full};
    }
};

struct Scenario {
    const char* name;
    unsigned width, height;
    float preference, blur, opacity;
    gui::Point position{0.5f, 0.5f};
    gui::OutputRect displayed{};
    bool fading{};
};

void compare_frame(Host& host, const Scenario& scene, std::ofstream& report, const std::filesystem::path& directory) {
    auto settings = host.ui().settings();
    settings.scale = scene.preference;
    settings.blur = scene.blur;
    settings.opacity = scene.opacity;
    settings.position_x = scene.position.x;
    settings.position_y = scene.position.y;
    require(host.ui().apply_settings(settings), "Could not configure the regional blur scenario");
    host.ui().set_visible(true);
    host.set_client_size(scene.width, scene.height);
    for (unsigned frame = 0; frame < 20; ++frame) host.frame(scene_time, step, false);
    if (scene.fading) {
        host.ui().set_visible(false);
        host.frame(scene_time, 4.0f * step, false);
    }

    const gui::Extent buffer{static_cast<float>(scene.width), static_cast<float>(scene.height)};
    const gui::OutputGeometry output{buffer, scene.displayed.size.width > 0.0f ? scene.displayed :
                                            gui::OutputRect{{}, buffer}};
    const auto layout = output.layout();
    const auto scale = output.framebuffer_scale();
    const auto capture = [&](Trace& trace, bool full) {
        const auto diagnostics = trace.observe(full);
        auto& io = ImGui::GetIO();
        io.DisplaySize = {layout.width, layout.height};
        io.DisplayFramebufferScale = {scale.x, scale.y};
        io.DeltaTime = step;
        ImGui_ImplDX11_NewFrame();
        host.ui().configure_adaptive(layout);
        host.ui().begin_frame(0.0f, false);
        host.renderer().draw_scene(scene_time, TestScene::contrast);
        const auto result = host.renderer().draw_gui(host.ui(), false, &diagnostics);
        require(result == (scene.blur > 0.0f && scene.opacity < 100.0f ? dx11::FrameGuiResult::blurred :
                            dx11::FrameGuiResult::drawn), "Unexpected blur path in the visual comparison");
        return host.renderer().capture();
    };

    Trace full, local;
    const auto reference = capture(full, true);
    const auto candidate = capture(local, false);
    const auto panel = host.ui().panel_rect();
    std::array<std::uint64_t, 256> histogram{};
    unsigned maximum = 0, exterior = 0;
    for (unsigned y = 0; y < scene.height; ++y) {
        for (unsigned x = 0; x < scene.width; ++x) {
            const auto offset = (1ull * y * scene.width + x) * 4;
            const auto px = static_cast<float>(x), py = static_cast<float>(y);
            const bool outside = px + 1.5f < panel.x * scale.x || px > panel.z * scale.x + 0.5f ||
                                 py + 1.5f < panel.y * scale.y || py > panel.w * scale.y + 0.5f;
            for (unsigned rgb = 0; rgb < 3; ++rgb) {
                const auto delta = static_cast<unsigned>(std::abs(reference.rgba[offset + rgb] - candidate.rgba[offset + rgb]));
                ++histogram[delta];
                maximum = std::max(maximum, delta);
                if (outside && delta) ++exterior;
            }
        }
    }

    const auto area = 1ull * scene.width * scene.height;
    if (scene.blur > 0.0f && scene.opacity < 100.0f) {
        require(full.copied == area && local.copied > 0 && local.copied < area &&
                local.downsampled < full.downsampled, std::format("{} failed to exercise both paths", scene.name));
    } else {
        require(!full.copied && !local.copied, "An inactive blur path recorded a copy");
    }
    const auto changed = area * 3 - histogram[0];
    report << std::format("{},{},{},{},{},{},{}\n", scene.name, full.copied, local.copied, maximum,
                          changed, exterior, local.bytes);
    if (scene.fading || scene.width == 3839 || maximum > 2 || exterior) {
        reference.save(directory / std::format("{}-full.png", scene.name));
        candidate.save(directory / std::format("{}-local.png", scene.name));
    }
    require(maximum <= 2 && exterior == 0 && histogram[0] + histogram[1] >= (area * 3 * 99 + 99) / 100,
            std::format("{} exceeded the pixel budget (max {}, exterior {})", scene.name, maximum, exterior));
}

void verify_thresholds(Host& host, std::ofstream& report) {
    host.ui().set_visible(true);
    host.set_client_size(780, 780);
    auto settings = host.ui().settings();
    settings.blur = 100.0f;
    settings.opacity = 55.0f;
    Trace trace;
    const auto diagnostics = trace.observe();
    const auto frame = [&](float scale) {
        trace = {};
        settings.scale = scale;
        require(host.ui().apply_settings(settings), "Could not adjust scale near the ROI threshold");
        host.frame(scene_time, step, false, &diagnostics);
        require(trace.copied > 0, "Threshold scenario failed to render blur");
        return trace.copied < 780ull * 780;
    };
    require(!frame(1.09f) && frame(1.03f) && frame(1.09f), "The two transition thresholds did not preserve the path");
    for (unsigned index = 0; index < 64; ++index) {
        require(frame(index % 2 ? 1.09f : 1.06f) && trace.allocations == 0,
                "The local path changed or reallocated inside the hysteresis band");
    }
    require(!frame(1.23f), "The full path was not restored above its threshold");
    for (unsigned index = 0; index < 64; ++index) {
        require(!frame(index % 2 ? 1.09f : 1.07f) && trace.allocations == 0,
                "The full path changed or reallocated inside the hysteresis band");
    }
    require(frame(1.03f), "The local path failed to return below its threshold");
    report << "PASS 128 scale changes in the hysteresis band, both transitions and no repeated allocations.\n";

    // The panel keeps its size at this height. The buffer widths straddle the
    // 62% entry threshold and both fit the already allocated local surfaces.
    require(frame(1.075f), "Resize fixture failed to start with local blur");
    for (unsigned index = 0; index < 64; ++index) {
        const unsigned width = index % 2 ? 760u : 800u;
        host.set_client_size(width, 780);
        trace = {};
        host.frame(scene_time, step, false, &diagnostics);
        require(trace.copied > 0 && trace.copied < 1ull * width * 780 && trace.allocations == 0,
                "A compatible resize lost hysteresis or reallocated the local blur surfaces");
    }
    report << "PASS 64 compatible real resizes straddling the entry threshold, no mode switch or blur allocation.\n";
}

std::optional<UINT64> creation_messages(ID3D11Device& device) {
    dx11::ComPtr<ID3D11InfoQueue> queue;
    if (FAILED(device.QueryInterface(IID_PPV_ARGS(&queue)))) return std::nullopt;
    D3D11_MESSAGE_ID ids[]{D3D11_MESSAGE_ID_CREATE_TEXTURE2D, D3D11_MESSAGE_ID_CREATE_BUFFER,
        D3D11_MESSAGE_ID_CREATE_RENDERTARGETVIEW, D3D11_MESSAGE_ID_CREATE_SHADERRESOURCEVIEW,
        D3D11_MESSAGE_ID_CREATE_PIXELSHADER};
    D3D11_INFO_QUEUE_FILTER filter{};
    filter.AllowList.NumIDs = static_cast<UINT>(std::size(ids));
    filter.AllowList.pIDList = ids;
    check_hr(queue->PushRetrievalFilter(&filter), "Filter graphics resource creation messages");
    const auto count = queue->GetNumStoredMessagesAllowedByRetrievalFilter();
    queue->PopRetrievalFilter();
    return count;
}

void verify_drag(Host& host, std::ofstream& report) {
    const auto window = host.window();
    auto settings = host.ui().settings();
    settings.scale = 1.50f;
    settings.position_x = settings.position_y = 0.5f;
    require(host.ui().apply_settings(settings), "Could not configure the 4K drag");
    host.set_client_size(3840, 2160);
    SendMessageW(window, WM_SETFOCUS, 0, 0);
    require(host.renderer().debug_issues() == 0, "D3D11 diagnostics before the drag");
    dx11::ComPtr<ID3D11InfoQueue> queue;
    if (SUCCEEDED(host.renderer().device().QueryInterface(IID_PPV_ARGS(&queue)))) {
        check_hr(queue->PushEmptyStorageFilter(), "Enable D3D11 allocation messages for the drag");
    }
    Trace trace;
    const auto diagnostics = trace.observe();
    for (unsigned frame = 0; frame < 24; ++frame) host.frame(scene_time, step, false, &diagnostics);
    require(trace.textures == 3 && trace.copied < 3840ull * 2160, "The 4K drag could not warm up regional surfaces");
    const auto capacity = trace.bytes;
    const auto initial = host.ui().panel_rect();
    const LONG x = static_cast<LONG>(initial.x) + 840;
    const LONG y = static_cast<LONG>(initial.y) + 15;
    SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
    host.frame(scene_time, step, false);
    SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    host.frame(scene_time, step, false);
    const auto creation_control = creation_messages(host.renderer().device());
    require(host.renderer().debug_issues() == 0, "D3D11 diagnostics during drag warm-up");
    trace = {};
    float rightmost = 0.0f;
    for (int frame = 0; frame < 1200; ++frame) {
        const int phase = frame % 200;
        const int dx = (phase < 100 ? phase : 200 - phase) * 22 - 1100;
        const int dy = ((frame / 100) % 2) ? 250 : -250;
        SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + dx, y + dy));
        trace.copied = 0;
        host.frame(scene_time, step, false, &diagnostics);
        require(trace.copied > 0 && trace.copied < 3840ull * 2160, "A fixed size drag left the regional path");
        rightmost = std::max(rightmost, host.ui().settings().position_x);
    }
    const auto creations = creation_messages(host.renderer().device());
    require(!creation_control || *creation_control == 0 || creations == 0,
            "The warmed drag created a D3D11 texture, view, shader or buffer");
    require(trace.textures == 0 && trace.allocations == 0, "A warmed fixed-size drag allocated a blur resource");
    require(rightmost > 0.98f && host.ui().settings().position_x < 0.02f && host.ui().settings().position_y > 0.98f,
            "The 4K drag did not move to the intended viewport edges");
    SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(x - 1100, y + 250));
    host.frame(scene_time, step, false);
    require(host.renderer().debug_issues() == 0, "D3D11 diagnostics after the drag");
    if (queue) queue->PopStorageFilter();
    report << std::format("PASS 1200 simulated mouse frames after warm-up, no blur allocation attempt. "
                          "Working textures {} bytes. Debug allocation stream: {}.\n",
                          capacity, creation_control && *creation_control != 0 ? "0 objects created" : "unavailable");
}

} // namespace

void verify_blur(Host& host, const std::filesystem::path& directory) {
    std::ofstream report(directory / "verification.txt", std::ios::trunc);
    require(report.good(), "Could not open regional blur verification report");
    report << "case,full_copy_pixels,local_copy_pixels,max_rgb_code,changed_channels,outside_channels,local_bytes\n";
    host.set_scene(TestScene::contrast);
    constexpr Scenario cases[]{
        {"720p",1280,720,0.85f,1,55,{0,0}},
        {"1080p",1920,1080,1.00f,17,83,{1,1}},
        {"1440p",2560,1440,1.50f,60,55,{1,0}},
        {"4k-odd",3839,2159,1.50f,100,55,{0,1}},
        {"5k",5120,2880,1.50f,100,83},
        {"ultrawide",3440,1440,1.00f,60,55},
        {"stretched",1599,1001,1.00f,100,55,{1,1},{{147,63},{1920,1080}}},
        {"material-below",3840,2160,1.12f,100,55},
        {"material-above",3840,2160,1.13f,100,55},
        {"fade",1920,1080,1.50f,100,55,{0,1},{},true},
        {"zero",1280,720,1.00f,0,55},
        {"opaque",1280,720,1.00f,100,100},
    };
    for (const auto& test : cases) compare_frame(host, test, report, directory);
    require(host.renderer().debug_issues() == 0, "D3D11 diagnostics after the comparison matrix");
    verify_thresholds(host, report);
    verify_drag(host, report);
    require(report.good(), "Could not write regional blur verification");
}

} // namespace nfs::host
