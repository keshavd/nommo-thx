#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace thx_interop {

class HrtfDirectionGrid {
public:
    HrtfDirectionGrid(std::size_t candidates_per_cell, std::span<const std::uint16_t> candidates,
                      std::span<const double> elevation, std::span<const double> azimuth);
    std::optional<std::size_t> select(std::array<double, 3> source) const noexcept;

private:
    std::size_t candidates_per_cell_;
    std::vector<std::uint16_t> candidates_;
    std::vector<std::array<double, 3>> directions_;
};

// Prepare the input to a forward complex DFT in the original cached-filter
// layout. Partition zero is the oldest partition. The first half is zero.
bool pack_cached_hrtf_partition(std::span<const float> left, std::span<const float> right,
                                std::size_t partition, std::span<float> interleaved) noexcept;

struct ComplexDftExecutor {
    void* context;
    bool (*execute)(void* context, std::span<const float> input, std::span<float> output) noexcept;
};

// One source in the cached frequency-domain path of VSImpl2019. Transforms use
// interleaved complex values and are unnormalized in both directions.
class DirectHrtfSource {
public:
    DirectHrtfSource(std::size_t block_frames, ComplexDftExecutor forward, ComplexDftExecutor inverse);
    void reset() noexcept;
    // Fade duration is clamped by the caller to a single block. Output planes
    // are distinct. The input may be one of the output planes.
    bool render(std::span<const float> input, std::span<const float> filter, float gain,
                std::size_t fade_frames, std::span<float> left, std::span<float> right) noexcept;

private:
    std::size_t block_frames_;
    ComplexDftExecutor forward_, inverse_;
    std::vector<float> previous_input_, previous_filter_;
    std::vector<float> signal_, signal_spectrum_, accumulation_, current_, previous_;
    float previous_gain_{};
    bool started_{};
};

} // namespace thx_interop
