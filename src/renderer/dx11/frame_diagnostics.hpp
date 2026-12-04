#pragma once

#include <cstdint>

namespace nfs::dx11 {

enum class FrameStage { copy, downsample, horizontal, vertical, composite, count };

// Optional synchronous observer. It runs on the render thread and must not wait.
struct FrameDiagnostics {
    void* data;
    void (*mark)(void*, FrameStage, bool begin, std::uint64_t pixels) noexcept;
    void (*texture_created)(void*, std::uint64_t bytes) noexcept;
    long (*allocation_result)(void*) noexcept{};
    bool force_full_blur{};

    [[nodiscard]] long check_allocation() const noexcept {
        return allocation_result ? allocation_result(data) : 0;
    }
};

} // namespace nfs::dx11
