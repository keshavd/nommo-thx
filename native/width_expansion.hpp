#pragma once

#include "biquad.hpp"
#include "crosstalk.hpp"
#include "render_bridge.hpp"

namespace thx_interop {

struct WidthTuning {
    std::array<BiquadCoefficients, 2> low_pass;
    std::array<BiquadCoefficients, 2> high_pass;
    // Section order is preserved. Each section pairs the two phase branches.
    std::array<std::array<BiquadCoefficients, 2>, 3> phase;
    double attenuation_magnitude;
};

class WidthExpansionCore final : public SpatialCore {
public:
    WidthExpansionCore(std::size_t block_frames, const WidthTuning& tuning,
                       const std::optional<CrosstalkTuning>& crosstalk = std::nullopt);
    BlockFormat format() const noexcept override { return {48000, block_frames_, 2}; }
    void reset() noexcept override;
    bool process(std::span<const float* const> input, Stereo output) noexcept override;

private:
    std::size_t block_frames_;
    std::array<std::array<BiquadCoefficients, 2>, 2> low_pass_;
    std::array<std::array<BiquadCoefficients, 2>, 2> high_pass_;
    std::array<std::array<BiquadCoefficients, 2>, 3> phase_;
    double attenuation_;
    std::array<std::array<BiquadState, 2>, 2> low_state_{}, high_state_{};
    std::array<std::array<BiquadState, 2>, 3> phase_low_{}, phase_sum_{}, phase_difference_{};
    std::optional<StereoCrosstalk> crosstalk_;
};

} // namespace thx_interop
