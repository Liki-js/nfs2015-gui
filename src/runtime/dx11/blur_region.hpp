#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nfs::dx11 {

struct BlurAxis {
    unsigned begin{}, extent{}, source_begin{}, source_extent{}, lattice{}, frame{};

    [[nodiscard]] float sample_offset() const {
        return static_cast<float>((static_cast<double>(begin) * frame / lattice - source_begin) / source_extent);
    }
    [[nodiscard]] float sample_scale() const {
        return static_cast<float>(static_cast<double>(extent) * frame / (lattice * source_extent));
    }
    [[nodiscard]] float texture_uv(float position, float display) const {
        return static_cast<float>((static_cast<double>(position) * lattice / display - begin) / extent);
    }
};

struct BlurRegion {
    BlurAxis x, y;
    [[nodiscard]] bool local() const { return x.extent != 0; }
};

inline BlurRegion blur_region(unsigned width, unsigned height, double left, double top,
                              double width_fraction, double height_fraction, unsigned halo,
                              const BlurRegion& previous) {
    if (!std::isfinite(left) || !std::isfinite(top) ||
        !(width_fraction > 0.0 && width_fraction <= 1.0 && height_fraction > 0.0 && height_fraction <= 1.0)) return {};

    const unsigned columns = (width + 1) / 2, rows = (height + 1) / 2;
    // Reserve room for either fractional edge of a moving panel.
    const auto required = [halo](double fraction, unsigned lattice) {
        return std::min(lattice, static_cast<unsigned>(std::ceil(fraction * lattice)) + halo * 2 + 2);
    };
    const unsigned minimum_width = required(width_fraction, columns);
    const unsigned minimum_height = required(height_fraction, rows);
    const std::uint64_t total = 1ull * columns * rows;
    constexpr unsigned enter_coverage = 62, exit_coverage = 76;
    const unsigned coverage_limit = previous.local() ? exit_coverage : enter_coverage;
    if (100ull * minimum_width * minimum_height >= coverage_limit * total) return {};

    const auto axis = [halo](unsigned frame, unsigned lattice, double position, unsigned minimum, unsigned retained) {
        constexpr unsigned quantum = 32;
        const unsigned grouped = std::min(lattice, (minimum + quantum - 1) / quantum * quantum);
        const unsigned extent = retained >= minimum && retained <= lattice && retained - minimum < 2 * quantum
            ? retained : grouped;
        const unsigned first_texel = static_cast<unsigned>(std::clamp(position * lattice, 0.0, double(lattice)));
        const unsigned begin = std::min(first_texel > halo ? first_texel - halo : 0u, lattice - extent);

        // Keep the entire half-resolution region aligned to the full-frame lattice.
        // Add both bilinear neighbors and a texel for integer rounding.
        const unsigned span = std::min(frame, (extent * frame + lattice - 1) / lattice + 3);
        const unsigned first_sample = begin * frame / lattice;
        const unsigned source_begin = std::min(first_sample > 0 ? first_sample - 1 : 0u, frame - span);
        return BlurAxis{begin, extent, source_begin, span, lattice, frame};
    };
    return {axis(width, columns, left, minimum_width, previous.x.extent),
            axis(height, rows, top, minimum_height, previous.y.extent)};
}

} // namespace nfs::dx11
