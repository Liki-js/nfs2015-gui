#include "host.hpp"

#include <dxgi1_4.h>
#include <Psapi.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <numeric>
#include <optional>
#include <span>
#include <stdexcept>

namespace nfs::host {
namespace {

using Clock = std::chrono::steady_clock;
constexpr float step = 1.0f / 60.0f;
constexpr float scene_time = 5.0f;
constexpr double mib = 1024.0 * 1024.0;

struct MemorySample {
    std::optional<double> private_mib, working_mib, local_video_mib;
};

MemorySample memory(Host& host) {
    MemorySample sample;
    PROCESS_MEMORY_COUNTERS_EX process{};
    process.cb = sizeof(process);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process), sizeof(process))) {
        sample.private_mib = static_cast<double>(process.PrivateUsage) / mib;
        sample.working_mib = static_cast<double>(process.WorkingSetSize) / mib;
    }
    dx11::ComPtr<IDXGIDevice> dxgi;
    dx11::ComPtr<IDXGIAdapter> adapter;
    dx11::ComPtr<IDXGIAdapter3> usage;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (SUCCEEDED(host.renderer().device().QueryInterface(IID_PPV_ARGS(&dxgi))) &&
        SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter.As(&usage)) &&
        SUCCEEDED(usage->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
        sample.local_video_mib = static_cast<double>(info.CurrentUsage) / mib;
    }
    return sample;
}

std::string memory_text(const MemorySample& sample) {
    const auto formatted = [](const std::optional<double>& value) {
        return value ? std::format("{:.1f}", *value) : std::string("n/a");
    };
    return std::format("private {}, working set {}, local video {} MiB",
                       formatted(sample.private_mib), formatted(sample.working_mib), formatted(sample.local_video_mib));
}

template<class T>
bool result(ID3D11DeviceContext& context, ID3D11Query& query, T& value, Clock::time_point deadline) {
    HRESULT status = S_FALSE;
    while (status == S_FALSE && Clock::now() < deadline) {
        status = context.GetData(&query, &value, sizeof(T), D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if (status == S_FALSE) Sleep(1);
    }
    return status == S_OK;
}

struct Distribution {
    double mean{}, median{}, p95{}, p99{};
};

constexpr auto stage_count = static_cast<std::size_t>(dx11::FrameStage::count);
constexpr std::array stage_names{"copy", "downsample", "horizontal", "vertical", "composite"};
static_assert(stage_names.size() == stage_count);

struct PassMeasurement {
    Clock::time_point started;
    double cpu_ms{};
    std::optional<double> gpu_ms;
    std::uint64_t pixels{};
    bool ran{};
};

struct FrameMeasurement {
    double cpu_ms{};
    std::optional<double> gpu_ms;
    const char* gpu_status{};
    FrameStatistics stats;
    std::array<PassMeasurement, stage_count> passes;
    std::uint64_t textures{}, texture_bytes{};
};

using PassQueries = std::array<std::array<dx11::ComPtr<ID3D11Query>, 2>, stage_count>;

struct PassCapture {
    ID3D11DeviceContext& context;
    FrameMeasurement& frame;
    const PassQueries& queries;
    bool timed;

    [[nodiscard]] dx11::FrameDiagnostics observer() noexcept {
        return {this, [](void* data, dx11::FrameStage stage, bool begin, std::uint64_t pixels) noexcept {
            auto& capture = *static_cast<PassCapture*>(data);
            const auto idx = static_cast<std::size_t>(stage);
            auto& pass = capture.frame.passes[idx];
            if (begin) {
                pass.ran = true;
                pass.pixels = pixels;
                if (capture.timed) capture.context.End(capture.queries[idx][0].Get());
                pass.started = Clock::now();
            } else {
                pass.cpu_ms = std::chrono::duration<double, std::milli>(Clock::now() - pass.started).count();
                if (capture.timed) capture.context.End(capture.queries[idx][1].Get());
            }
        }, [](void* data, std::uint64_t bytes) noexcept {
            auto& frame = static_cast<PassCapture*>(data)->frame;
            ++frame.textures;
            frame.texture_bytes += bytes;
        }};
    }
};

Distribution distribution(std::vector<double> data) {
    std::ranges::sort(data);
    const auto at = [&](double q) {
        const auto index = static_cast<std::size_t>(std::ceil(q * static_cast<double>(data.size()))) - 1;
        return data[index];
    };
    return {std::accumulate(data.begin(), data.end(), 0.0) / static_cast<double>(data.size()),
            at(0.5), at(0.95), at(0.99)};
}

std::string distribution_text(const Distribution& values) {
    return std::format("{:.3f} / {:.3f} / {:.3f} / {:.3f}", values.mean, values.median, values.p95, values.p99);
}

void click_known(Host& host, const char* label) {
    struct Hit { const char* label; ImVec2 center{}; bool found{}; } hit{label};
    host.ui().watch({&hit, [](void* object, const char* name, ImVec2 first, ImVec2 last) {
        auto& target = *static_cast<Hit*>(object);
        if (std::string_view(name) == target.label) {
            target.center = {(first.x + last.x) * 0.5f, (first.y + last.y) * 0.5f};
            target.found = true;
        }
    }});
    host.frame(scene_time, step);
    host.ui().watch({});
    if (!hit.found) throw std::runtime_error(std::format("Profile target not visible: {}", label));
    const LPARAM where = MAKELPARAM(static_cast<short>(hit.center.x), static_cast<short>(hit.center.y));
    SendMessageW(host.window(), WM_MOUSEMOVE, 0, where);
    host.frame(scene_time, step);
    SendMessageW(host.window(), WM_LBUTTONDOWN, MK_LBUTTON, where);
    host.frame(scene_time, step);
    SendMessageW(host.window(), WM_LBUTTONUP, 0, where);
    for (int frame = 0; frame < 16; ++frame) host.frame(scene_time, step);
    if (GImGui->OpenPopupStack.empty()) throw std::runtime_error("Profile popup failed to open");
}

} // namespace

void benchmark(Host& host, std::ostream& output, unsigned count, std::ostream* samples, std::ostream* passes) {
    constexpr unsigned batch_size = 48;
    struct Profile {
        const char* label;
        bool visible;
        float blur;
        bool effects;
        bool rgb{};
        const char* popup{};
        bool transitions{};
        float scale{1.0f};
    };
    constexpr Profile profiles[] = {
        {"closed", false, 0, false}, {"open, no blur", true, 0, false}, {"open, blur", true, 60, false},
        {"open, blur and effects", true, 60, true}, {"open, blur and RGB", true, 60, true, true},
        {"color picker", true, 60, true, false, "Edit test color"},
        {"combo popup", true, 60, true, false, "Test combo box"},
        {"reversing transitions", true, 60, true, false, nullptr, true},
        {"scale 1.50x", true, 60, true, false, nullptr, false, 1.5f},
        {"scale 1.50x max blur", true, 100, true, false, nullptr, false, 1.5f}
    };
    auto& context = host.renderer().context();
    const auto create_query = [&host](D3D11_QUERY type) {
        dx11::ComPtr<ID3D11Query> query;
        const D3D11_QUERY_DESC desc{type, 0};
        if (FAILED(host.renderer().device().CreateQuery(&desc, &query))) query.Reset();
        return query;
    };
    auto disjoint = create_query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    std::array<dx11::ComPtr<ID3D11Query>, batch_size * 2> times;
    for (auto& timer : times) timer = create_query(D3D11_QUERY_TIMESTAMP);
    bool timestamps = disjoint && std::ranges::all_of(times, [](const auto& time) { return time.Get() != nullptr; });
    std::array<PassQueries, batch_size> pass_times;
    if (passes && timestamps) {
        for (auto& frame : pass_times) {
            for (auto& pass : frame) {
                for (auto& timer : pass) {
                    timer = create_query(D3D11_QUERY_TIMESTAMP);
                    timestamps = timestamps && timer.Get() != nullptr;
                }
            }
        }
    }
    const char* timer_label = host.renderer().software() ? "WARP" : "GPU";
    output << std::format("\n{}x{}, {} frames per profile, no Present; mean / p50 / p95 / p99 in ms\n",
                          host.renderer().width(), host.renderer().height(), count);
    if (samples) *samples << "profile,frame,cpu_ms,gpu_ms,gpu_status,fullscreen_passes,copies,gui_draws\n";
    if (passes) *passes << "profile,frame,stage,cpu_ms,gpu_ms,gpu_status,pixels,new_textures,new_texture_bytes\n";
    bool complete = true;
    bool read_timestamps = timestamps;
    // Keep the existing nine profiles in the quick verification.
    const auto selected = std::span(profiles).first(std::size(profiles) - (samples ? 0u : 1u));
    for (const auto& profile : selected) {
        auto& ui = host.ui();
        ui.cancel_input();
        ui.set_visible(profile.visible);
        auto settings = ui.settings();
        settings.blur = profile.blur;
        settings.accent.animated = profile.rgb;
        settings.scale = profile.scale;
        if (!ui.apply_settings(settings)) throw std::logic_error("Invalid benchmark settings");
        for (int frame = 0; frame < 24; ++frame) host.frame(scene_time, step, profile.effects);
        if (profile.popup) click_known(host, profile.popup);
        std::vector<FrameMeasurement> measured(count);
        std::string_view gpu_status = read_timestamps ? "ok" : timestamps ? "queries_pending" : "query_creation_failed";
        for (unsigned first = 0; first < count; first += batch_size) {
            const unsigned size = std::min(batch_size, count - first);
            if (read_timestamps) context.Begin(disjoint.Get());
            for (unsigned index = 0; index < size; ++index) {
                const unsigned frame = first + index;
                auto& measurement = measured[frame];
                if (profile.transitions && frame % 6 == 0) ui.toggle();
                if (read_timestamps) context.End(times[index * 2].Get());
                PassCapture capture{context, measurement, pass_times[index], read_timestamps};
                const auto observer = capture.observer();
                const auto start = Clock::now();
                host.frame(scene_time + static_cast<float>(frame) * step, step, profile.effects,
                           passes ? &observer : nullptr);
                measurement.cpu_ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
                if (read_timestamps) context.End(times[index * 2 + 1].Get());
                measurement.stats = host.frame_statistics();
                measurement.gpu_status = gpu_status.data();
            }
            if (!read_timestamps) continue;

            context.End(disjoint.Get());
            context.Flush();
            const auto deadline = Clock::now() + std::chrono::seconds(8);
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
            if (!result(context, *disjoint.Get(), timing, deadline)) {
                gpu_status = "disjoint_read_failed";
                read_timestamps = false;
            } else if (timing.Disjoint || timing.Frequency == 0) {
                gpu_status = timing.Disjoint ? "disjoint" : "zero_frequency";
            }
            for (unsigned index = 0; index < size; ++index) {
                auto& measurement = measured[first + index];
                if (gpu_status == "ok") {
                    UINT64 begin{}, end{};
                    if (!result(context, *times[index * 2].Get(), begin, deadline) ||
                        !result(context, *times[index * 2 + 1].Get(), end, deadline)) {
                        gpu_status = "timestamp_read_failed";
                        read_timestamps = false;
                    } else if (end < begin) {
                        measurement.gpu_status = "reversed_timestamp";
                        continue;
                    } else {
                        measurement.gpu_ms = static_cast<double>(end - begin) * 1000.0 /
                                             static_cast<double>(timing.Frequency);
                        if (passes) {
                            for (std::size_t k = 0; k < stage_count; ++k) {
                                auto& pass = measurement.passes[k];
                                if (!pass.ran) continue;
                                UINT64 from{}, to{};
                                if (!result(context, *pass_times[index][k][0].Get(), from, deadline) ||
                                    !result(context, *pass_times[index][k][1].Get(), to, deadline) ||
                                    from < begin || to > end || to < from) {
                                    gpu_status = "pass_timestamp_read_failed";
                                    read_timestamps = false;
                                    measurement.gpu_ms.reset();
                                    break;
                                }
                                pass.gpu_ms = static_cast<double>(to - from) * 1000.0 /
                                              static_cast<double>(timing.Frequency);
                            }
                        }
                    }
                }
                measurement.gpu_status = gpu_status.data();
            }
            if (read_timestamps) gpu_status = "ok";
        }

        std::vector<double> cpu, gpu;
        cpu.reserve(count);
        gpu.reserve(count);
        FrameStatistics totals;
        const bool blurred = profile.visible && profile.blur > 0;
        for (unsigned index = 0; index < count; ++index) {
            const auto& measurement = measured[index];
            const auto stats = measurement.stats;
            totals.fullscreen_passes += stats.fullscreen_passes;
            totals.gui_draws += stats.gui_draws;
            totals.frame_copies += stats.frame_copies;
            if (!profile.transitions &&
                (stats.fullscreen_passes != (blurred ? 4u : 1u) || stats.frame_copies != (blurred ? 1u : 0u))) {
                throw std::runtime_error(std::format("Unexpected graphics work in {} frame {}", profile.label, index));
            }
            cpu.push_back(measurement.cpu_ms);
            if (measurement.gpu_ms) gpu.push_back(*measurement.gpu_ms);
            if (samples) {
                *samples << std::format("\"{}\",{},{:.6f},{},{},{},{},{}\n", profile.label, index, measurement.cpu_ms,
                    measurement.gpu_ms ? std::format("{:.6f}", *measurement.gpu_ms) : "",
                    measurement.gpu_status, stats.fullscreen_passes, stats.frame_copies, stats.gui_draws);
            }
            if (passes) {
                for (std::size_t k = 0; k < stage_count; ++k) {
                    const auto& pass = measurement.passes[k];
                    if (!pass.ran) continue;
                    *passes << std::format("\"{}\",{},{},{:.6f},{},{},{},{},{}\n", profile.label, index,
                        stage_names[k], pass.cpu_ms, pass.gpu_ms ? std::format("{:.6f}", *pass.gpu_ms) : "",
                        measurement.gpu_status, pass.pixels, measurement.textures, measurement.texture_bytes);
                }
            }
        }
        const bool profile_complete = gpu.size() == count;
        complete = complete && profile_complete;
        output << std::format("{:<23} CPU {} | {} {} | fullscreen {:.1f}, copies {:.1f}, GUI draws {:.1f} | {}\n",
            profile.label, distribution_text(distribution(std::move(cpu))), timer_label,
            profile_complete ? distribution_text(distribution(std::move(gpu))) :
                               std::format("unavailable ({}/{} samples)", gpu.size(), count),
            static_cast<double>(totals.fullscreen_passes) / count,
            static_cast<double>(totals.frame_copies) / count,
            static_cast<double>(totals.gui_draws) / count,
            memory_text(memory(host)));
    }
    auto settings = host.ui().settings();
    settings.scale = 1.0f;
    settings.accent.animated = false;
    if (!host.ui().apply_settings(settings)) throw std::logic_error("Invalid post-benchmark settings");
    host.ui().cancel_input();
    host.frame(scene_time, step, true);
    if (samples && !complete) throw std::runtime_error("Incomplete GPU timestamp samples. See frames.csv.");
}

void soak(Host& host, unsigned seconds, std::ostream& output, unsigned recovery_interval) {
    const auto period = std::chrono::seconds(recovery_interval);
    if (recovery_interval != 0 && !host.renderer().debug_layer()) {
        throw std::runtime_error("Recovery soak requires the D3D11 debug layer");
    }
    auto& ui = host.ui();
    ui.set_visible(true);
    for (int frame = 0; frame < 24; ++frame) host.frame(scene_time, step, true);
    for (int cycle = 0; cycle < 3; ++cycle) {
        host.set_client_size(1024 + static_cast<unsigned>(cycle) * 128, 640 + static_cast<unsigned>(cycle) * 80);
        host.frame(scene_time, step, true);
        check_hr(host.renderer().present(), "Present warm-up frame");
    }
    const auto started = Clock::now();
    const auto end = started + std::chrono::seconds(seconds);
    auto next_log = started;
    auto next_change = started;
    auto next_recovery = started + period;
    unsigned frames{}, changes{}, max_tracks{}, occluded{}, recovered{};
    output << "\nSoak using Present and bounded resize/visibility changes:\n";
    while (Clock::now() < end) {
        if (Clock::now() >= next_change) {
            next_change += std::chrono::milliseconds(520);
            const unsigned phase = changes++ % 4;
            host.set_client_size(phase % 2 == 0 ? 1024 : 1280, phase % 2 == 0 ? 640 : 800);
            ui.set_visible(phase != 2);
            auto settings = ui.settings();
            settings.accent.animated = phase == 1;
            settings.blur = phase == 0 ? 30.0f : 60.0f;
            if (!ui.apply_settings(settings)) throw std::logic_error("Invalid soak settings");
        }
        if (recovery_interval != 0 && Clock::now() >= next_recovery) {
            if (host.renderer().debug_issues() != 0) throw std::runtime_error("D3D11 diagnostics before recovery");
            const auto settings = ui.settings();
            const bool visible = ui.visible();
            host.recreate_graphics(/*recreate_context=*/true);
            if (host.retired_device_objects() != 0u || !host.renderer().debug_layer()) {
                throw std::runtime_error("Recovery retained GPU objects or diagnostics are unavailable");
            }
            if (ImGui::GetFrameCount() != 0 || ui.settings() != settings || ui.visible() != visible) {
                throw std::runtime_error("Recovery did not replace the context or retain GUI state");
            }
            SendMessageW(host.window(), WM_SETFOCUS, 0, 0);
            output << std::format("Recovery {} passed at frame {}, retired GPU objects 0.\n", ++recovered, frames);
            next_recovery = Clock::now() + period;
        }
        const float elapsed = std::chrono::duration<float>(Clock::now() - started).count();
        host.frame(elapsed, step, true);
        const HRESULT status = host.renderer().present();
        check_hr(status, "Present soak frame");
        if (status == DXGI_STATUS_OCCLUDED) ++occluded;
        ++frames;
        max_tracks = std::max(max_tracks, static_cast<unsigned>(ui.animation_tracks()));
        if (Clock::now() >= next_log) {
            output << std::format("{:.1f}s, {} frames, {} tracks, {}\n",
                                  elapsed, frames, ui.animation_tracks(), memory_text(memory(host)));
            next_log = Clock::now() + std::chrono::seconds(5);
        }
        Sleep(3);
    }
    if (frames < std::min(seconds * 16u, 60u) || changes < 2 || max_tracks >= 160 ||
        (recovery_interval != 0 && recovered < 2) ||
        host.renderer().debug_issues() != 0) {
        throw std::runtime_error("Soak failed the workload, draw lifetime or diagnostics checks");
    }
    output << std::format("PASS {} frames in {:.1f}s, {} state changes, {} occluded presents, peak {} tracks, final {}.\n",
                          frames, std::chrono::duration<double>(Clock::now() - started).count(), changes,
                          occluded, max_tracks, memory_text(memory(host)));
    if (recovery_interval != 0) output << std::format("PASS {} DX11 device and ImGui context recreations.\n", recovered);
}

} // namespace nfs::host
