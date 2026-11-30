#pragma once

#include "frame_session.hpp"
#include "log.hpp"
#include "window_input.hpp"

namespace nfs::game {

class Runtime {
public:
    Runtime(const std::filesystem::path& assets, const std::filesystem::path& settings,
            const LoadSettingsResult& loaded, const std::filesystem::path& log);
    ~Runtime(); // The installed instance lives until process exit.

    [[nodiscard]] std::optional<BindingId> before_present(IDXGISwapChain& chain) noexcept;
    void after_present(BindingId binding, HRESULT result) noexcept;
    Log& log() { return log_; }

private:
    struct Target {
        IDXGISwapChain* chain;
        HWND window;
        DWORD thread;
        BindingId binding;
        RuntimeTime last_present;
    };
    enum class PresentProgress { idle, in_flight, completed };
    struct PresentCompletion {
        BindingId binding;
        HRESULT result;
        features::FrameRateClock::time_point finished;
    };

    void service(RuntimeTime now);
    bool transition(RuntimeState state, RuntimeTime now) noexcept;
    void schedule_deadline(RuntimeTime now) noexcept;
    void disable(RuntimeTime now) noexcept;
    void recover(RuntimeTime now, RuntimeTime delay);
    void start_window_operation(BindingId binding, WindowAction action, RuntimeTime now);
    void send_window_operation(RuntimeTime now);
    void allow_window_input(RuntimeTime now);
    void bind(IDXGISwapChain& chain, const DXGI_SWAP_CHAIN_DESC& desc, DWORD thread, RuntimeTime now);
    [[nodiscard]] bool can_change_owner(DWORD thread) const noexcept;
    [[nodiscard]] std::optional<BindingId> prepare(IDXGISwapChain& chain, DWORD thread, RuntimeTime now);
    void consume_present(DWORD thread, RuntimeTime now);
    void service_on_worker() noexcept;
    static void notify_window(void* self) noexcept;
    static void CALLBACK on_window(PTP_CALLBACK_INSTANCE, void* self, PTP_WORK) noexcept;
    static void CALLBACK on_deadline(PTP_CALLBACK_INSTANCE, void* self, PTP_TIMER) noexcept;

    Log log_;
    WindowInput input_;
    features::PresentFrameRateSource frame_rate_source_;
    const features::FrameRate frame_rate_{frame_rate_source_};
    FrameSession frame_;
    RuntimeLifecycle lifecycle_;
    std::mutex graphics_;
    // A single selected caller writes the completion; readers use graphics_ and acquire the publication.
    std::atomic<PresentProgress> present_progress_{PresentProgress::idle};
    PresentCompletion completion_{};
    std::optional<Target> target_; // Retained after retirement only for cleanup on a permitted thread.
    std::optional<WindowOperation> shutdown_operation_;
    RuntimeTime quiet_until_{}, retry_at_{}, next_window_send_{};
    PTP_TIMER deadline_timer_{};
    PTP_WORK window_work_{};
};

} // namespace nfs::game
