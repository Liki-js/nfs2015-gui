#include "runtime.hpp"

#include <format>
#include <stdexcept>

namespace nfs::game {
namespace {

using enum RuntimeState;
constexpr RuntimeTime owner_quiet_period = 500;
constexpr RuntimeTime device_retry_delay = 1000;
constexpr RuntimeTime window_retry_delay = 250;
constexpr GUID binding_tag{0x90a4b689, 0xff46, 0x4d82, {0x8b, 0x91, 0x73, 0x46, 0x5d, 0xf1, 0x3c, 0xba}};

const char* name(RuntimeState state) noexcept {
    switch (state) {
    case waiting_for_target: return "WaitingForTarget";
    case binding: return "Binding";
    case ready: return "Ready";
    case suspended: return "Suspended";
    case recovering: return "Recovering";
    case disabled: return "Disabled";
    }
    return "Unknown";
}

bool describe_target(IDXGISwapChain& chain, DXGI_SWAP_CHAIN_DESC& desc) noexcept {
    if (FAILED(chain.GetDesc(&desc)) || desc.SampleDesc.Count != 1 ||
        (desc.BufferDesc.Format != DXGI_FORMAT_R8G8B8A8_UNORM &&
         desc.BufferDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM)) return false;
    const HWND window = desc.OutputWindow;
    DWORD process{};
    RECT client{};
    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId() &&
        IsWindowVisible(window) && !GetWindow(window, GW_OWNER) && GetAncestor(window, GA_ROOT) == window &&
        GetClientRect(window, &client) && client.right > 0 && client.bottom > 0;
}

bool carries_binding(IDXGISwapChain& chain, BindingId binding) noexcept {
    BindingId tag{};
    UINT size = sizeof(tag);
    return SUCCEEDED(chain.GetPrivateData(binding_tag, &size, &tag)) && size == sizeof(tag) && tag == binding;
}

} // namespace

Runtime::Runtime(const std::filesystem::path& assets, const std::filesystem::path& settings,
                 const LoadSettingsResult& loaded, const std::filesystem::path& log)
    : log_(log), input_(loaded.settings.menu_key, this, notify_window), frame_(log_, assets, settings, loaded, frame_rate_) {
    deadline_timer_ = CreateThreadpoolTimer(on_deadline, this, nullptr);
    if (!deadline_timer_) throw std::runtime_error("Could not create the Internal ASI deadline timer");
    window_work_ = CreateThreadpoolWork(on_window, this, nullptr);
    if (!window_work_) {
        CloseThreadpoolTimer(deadline_timer_);
        throw std::runtime_error("Could not create the Internal ASI window-event callback");
    }
}

Runtime::~Runtime() {
    CloseThreadpoolTimer(deadline_timer_);
    CloseThreadpoolWork(window_work_);
}

bool Runtime::transition(RuntimeState state, RuntimeTime now) noexcept {
    const auto previous = lifecycle_.state();
    const auto previous_deadline = lifecycle_.deadline();
    if (!lifecycle_.transition(state, now)) return false;
    if (state != ready) input_.revoke();
    if (previous_deadline != lifecycle_.deadline()) schedule_deadline(now);
    try {
        log_.info(std::format("Lifecycle {} -> {} binding={}", name(previous), name(state), lifecycle_.binding()));
    } catch (...) {
        OutputDebugStringA("NFS2015Gui: could not log a lifecycle transition.\n");
    }
    return true;
}

void Runtime::schedule_deadline(RuntimeTime now) noexcept {
    auto deadline = lifecycle_.deadline();
    if (!deadline) {
        SetThreadpoolTimer(deadline_timer_, nullptr, 0, 0);
        return;
    }
    if (lifecycle_.awaiting_window() && next_window_send_ && next_window_send_ < deadline) {
        deadline = next_window_send_;
    }
    LARGE_INTEGER relative{};
    relative.QuadPart = -static_cast<LONGLONG>(deadline > now ? deadline - now : 1) * 10000;
    FILETIME due{relative.LowPart, static_cast<DWORD>(relative.HighPart)};
    SetThreadpoolTimer(deadline_timer_, &due, 0, 0);
}

void Runtime::disable(RuntimeTime now) noexcept {
    input_.revoke();
    if (!transition(disabled, now)) return;
    frame_rate_source_.end_session();
    if (target_) {
        try {
            const auto request = lifecycle_.retire_window(target_->binding);
            if (input_.publish(target_->window, request)) {
                shutdown_operation_ = request;
                notify_window(this);
            }
        } catch (...) {
            OutputDebugStringA("NFS2015Gui: input remains passive while the window finishes cleanup.\n");
        }
    }
}

void Runtime::recover(RuntimeTime now, RuntimeTime delay) {
    if (!transition(recovering, now)) {
        disable(now);
        return;
    }
    frame_rate_source_.end_session();
    quiet_until_ = 0;
    retry_at_ = now + delay;
    start_window_operation(target_->binding, WindowAction::detach, now);
}

void Runtime::start_window_operation(BindingId binding, WindowAction action, RuntimeTime now) {
    const auto request = lifecycle_.request(binding, action);
    if (!request || !input_.publish(target_->window, *request)) {
        disable(now);
        return;
    }
    next_window_send_ = now;
    notify_window(this);
}

void Runtime::send_window_operation(RuntimeTime now) {
    if (!target_ || !lifecycle_.awaiting_window() || now < next_window_send_) return;
    next_window_send_ = now + window_retry_delay;
    input_.dispatch(*lifecycle_.operation());
}

void Runtime::service(RuntimeTime now) {
    const auto state = lifecycle_.state();
    if (state == disabled || state == waiting_for_target) return;
    if (target_ && (input_.destroyed(target_->binding) || (state != ready && !IsWindow(target_->window)))) {
        if (transition(waiting_for_target, now)) {
            frame_rate_source_.end_session();
            input_.discard_bootstrap(target_->window, target_->binding);
        }
        return;
    }
    if (lifecycle_.deadline() && now >= lifecycle_.deadline()) {
        disable(now);
        return;
    }
    if (lifecycle_.awaiting_window() && input_.completed(*lifecycle_.operation())) {
        lifecycle_.confirm(*lifecycle_.operation());
    }
}

void Runtime::allow_window_input(RuntimeTime now) {
    if (!target_ || !lifecycle_.window_confirmed() || now < quiet_until_) return;
    const auto operation = *lifecycle_.operation();
    if (!transition(ready, now)) return;
    if (!input_.authorize(target_->window, operation)) {
        service(now);
        if (lifecycle_.state() == ready) recover(now, device_retry_delay);
    }
}

void Runtime::bind(IDXGISwapChain& chain, const DXGI_SWAP_CHAIN_DESC& desc, DWORD thread, RuntimeTime now) {
    if (!transition(binding, now)) return;
    frame_.release_device();
    target_ = Target{&chain, desc.OutputWindow, thread, lifecycle_.binding(), now};
    quiet_until_ = 0;
    next_window_send_ = 0;
    try {
        frame_.bind(chain);
        check_hr(chain.SetPrivateData(binding_tag, sizeof(target_->binding), &target_->binding), "Tag the bound swap chain");
    } catch (const std::exception& error) {
        recover(GetTickCount64(), device_retry_delay);
        frame_.release_device();
        log_.warn(error.what());
        return;
    }
    input_.set_target_available(true);
    frame_rate_source_.begin_session();
    log_.info(std::format("Present chain={} render_tid={} window_tid={} {}x{} format={} effect={} buffers={}",
        static_cast<void*>(&chain), thread, GetWindowThreadProcessId(target_->window, nullptr),
        desc.BufferDesc.Width, desc.BufferDesc.Height, static_cast<unsigned>(desc.BufferDesc.Format),
        static_cast<unsigned>(desc.SwapEffect), desc.BufferCount));
    start_window_operation(target_->binding, WindowAction::attach, GetTickCount64());
}

bool Runtime::can_change_owner(DWORD thread) const noexcept {
    if (present_progress_.load(std::memory_order_acquire) == PresentProgress::in_flight) return false;
    return !target_ || thread == target_->thread || frame_.can_transfer_owner();
}

std::optional<BindingId> Runtime::prepare(IDXGISwapChain& chain, DWORD thread, RuntimeTime now) {
    service(now);
    consume_present(thread, now);
    if (lifecycle_.state() == disabled) {
        if (target_ && thread == target_->thread && can_change_owner(thread)) {
            frame_.release_device();
            target_.reset();
        }
        return std::nullopt;
    }

    const bool current = target_ && target_->chain == &chain && target_->thread == thread;
    if (current && lifecycle_.binding() &&
        present_progress_.load(std::memory_order_acquire) == PresentProgress::idle && !carries_binding(chain, target_->binding)) {
        recover(now, 0);
        frame_.release_device();
        return std::nullopt;
    }
    if (lifecycle_.binding() && !current) {
        const bool same_chain = target_->chain == &chain;
        const bool active_owner = now - target_->last_present < owner_quiet_period;
        if (same_chain && (active_owner || !can_change_owner(thread))) {
            quiet_until_ = now + owner_quiet_period;
            if (transition(suspended, now)) start_window_operation(target_->binding, WindowAction::cancel, now);
            return std::nullopt;
        }
        DXGI_SWAP_CHAIN_DESC candidate{};
        if (active_owner || !can_change_owner(thread) || !describe_target(chain, candidate)) return std::nullopt;
        recover(now, 0);
    }

    if (!lifecycle_.binding()) {
        if (lifecycle_.state() == disabled || !can_change_owner(thread)) return std::nullopt;
        if (lifecycle_.state() == recovering) {
            if (target_ && thread == target_->thread && frame_.bound()) frame_.release_device();
            if (lifecycle_.state() == disabled || !lifecycle_.window_confirmed() ||
                (lifecycle_.state() == recovering && now < retry_at_)) return std::nullopt;
        }
        DXGI_SWAP_CHAIN_DESC desc{};
        if (!describe_target(chain, desc)) return std::nullopt;
        consume_present(thread, now);
        bind(chain, desc, thread, now);
        if (!lifecycle_.binding()) return std::nullopt;
    }

    if (present_progress_.load(std::memory_order_acquire) != PresentProgress::idle) return std::nullopt;
    target_->last_present = now;
    if (lifecycle_.state() != ready) {
        const auto current_time = GetTickCount64();
        service(current_time);
        if (lifecycle_.binding()) allow_window_input(current_time);
    }
    const auto generation = lifecycle_.binding();
    if (!generation) return std::nullopt;
    if (lifecycle_.state() == ready) {
        try {
            frame_.render(chain, target_->window, input_);
        } catch (const std::exception& error) {
            recover(GetTickCount64(), device_retry_delay);
            frame_.release_device();
            log_.warn(error.what());
            return std::nullopt;
        }
    }
    present_progress_.store(PresentProgress::in_flight, std::memory_order_release);
    return generation;
}

std::optional<BindingId> Runtime::before_present(IDXGISwapChain& chain) noexcept {
    try {
        const std::unique_lock lock(graphics_, std::try_to_lock);
        if (lock) {
            try {
                return prepare(chain, GetCurrentThreadId(), GetTickCount64());
            } catch (...) {
                disable(GetTickCount64());
            }
        }
    } catch (...) {
        input_.revoke();
    }
    return std::nullopt;
}

void Runtime::consume_present(DWORD thread, RuntimeTime now) {
    if (present_progress_.load(std::memory_order_acquire) != PresentProgress::completed) return;
    const auto [generation, result, finished] = completion_;
    const bool valid = lifecycle_.accepts(generation);
    const bool device_error = result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET;
    const bool on_owner = target_ && thread == target_->thread;
    if (valid && FAILED(result) && !device_error && !on_owner) return;
    present_progress_.store(PresentProgress::idle, std::memory_order_release);
    if (!valid) return;
    const auto session = frame_rate_source_.session();
    if (result == S_OK) {
        if (session) frame_rate_source_.record(*session, finished);
        return;
    }
    if (SUCCEEDED(result)) {
        if (session) frame_rate_source_.pause(*session);
        return;
    }
    if (session) frame_rate_source_.interrupt(*session, features::FrameRateStatus::error);
    if (!device_error && !frame_.device_removed()) return;
    recover(now, device_retry_delay);
    if (on_owner) frame_.release_device();
    log_.warn(std::format("Present reported device loss (0x{:08X})", static_cast<unsigned long>(result)));
}

void Runtime::after_present(BindingId generation, HRESULT result) noexcept {
    completion_ = {generation, result, features::FrameRateClock::now()};
    present_progress_.store(PresentProgress::completed, std::memory_order_release);
    try {
        const std::unique_lock lock(graphics_, std::try_to_lock);
        if (lock) {
            try {
                const auto now = GetTickCount64();
                service(now);
                consume_present(GetCurrentThreadId(), now);
            } catch (...) {
                disable(GetTickCount64());
            }
        } else if (FAILED(result)) {
            notify_window(this);
        }
    } catch (...) {
        input_.revoke();
    }
}

void Runtime::service_on_worker() noexcept {
    try {
        const std::scoped_lock lock(graphics_);
        const auto now = GetTickCount64();
        try {
            service(now);
            consume_present(0, now);
            if (shutdown_operation_) {
                input_.dispatch(*shutdown_operation_);
                shutdown_operation_.reset();
            } else {
                send_window_operation(now);
                schedule_deadline(now);
            }
        } catch (...) {
            disable(now);
        }
    } catch (...) {
        input_.revoke();
    }
}

void Runtime::notify_window(void* self) noexcept {
    SubmitThreadpoolWork(static_cast<Runtime*>(self)->window_work_);
}

void CALLBACK Runtime::on_window(PTP_CALLBACK_INSTANCE, void* self, PTP_WORK) noexcept {
    static_cast<Runtime*>(self)->service_on_worker();
}

void CALLBACK Runtime::on_deadline(PTP_CALLBACK_INSTANCE, void* self, PTP_TIMER) noexcept {
    static_cast<Runtime*>(self)->service_on_worker();
}

} // namespace nfs::game
