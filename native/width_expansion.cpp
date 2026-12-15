#include "width_expansion.hpp"

#include <cmath>
#include <stdexcept>

namespace thx_interop {

namespace {

template<std::size_t Sections>
std::array<double, 2> cascade(const std::array<std::array<BiquadCoefficients, 2>, Sections>& coefficients,
                              std::array<std::array<BiquadState, 2>, Sections>& state,
                              std::array<double, 2> samples) noexcept {
    for (std::size_t section = 0; section < Sections; ++section) {
        samples = process_biquad_pair(coefficients[section], state[section], samples);
    }
    return samples;
}

} // namespace

WidthExpansionCore::WidthExpansionCore(std::size_t block_frames, const WidthTuning& tuning,
                                       const std::optional<CrosstalkTuning>& crosstalk)
    : block_frames_(block_frames), phase_(tuning.phase), attenuation_(tuning.attenuation_magnitude) {
    if (!block_frames_ || !std::isfinite(attenuation_) || attenuation_ < 0) {
        throw std::invalid_argument("invalid width expansion tuning or block size");
    }
    for (std::size_t section = 0; section < low_pass_.size(); ++section) {
        low_pass_[section].fill(tuning.low_pass[section]);
        high_pass_[section].fill(tuning.high_pass[section]);
    }
    if (crosstalk) crosstalk_.emplace(*crosstalk);
}

void WidthExpansionCore::reset() noexcept {
    low_state_ = {};
    high_state_ = {};
    phase_low_ = {};
    phase_sum_ = {};
    phase_difference_ = {};
    if (crosstalk_) crosstalk_->reset();
}

bool WidthExpansionCore::process(std::span<const float* const> input, Stereo output) noexcept {
    if (input.size() != 2 || !input[0] || !input[1] || !output[0] || !output[1]) {
        return false;
    }
    for (std::size_t i = 0; i < block_frames_; ++i) {
        const std::array<double, 2> stereo{input[0][i], input[1][i]};
        const auto low = cascade(phase_, phase_low_, cascade(low_pass_, low_state_, stereo));
        const auto high = cascade(high_pass_, high_state_, stereo);
        const double sum = high[0] + high[1];
        const double difference = high[0] - high[1];
        const auto phased_sum = cascade(phase_, phase_sum_, {sum, sum});
        const auto phased_difference = cascade(phase_, phase_difference_, {difference, difference});
        output[0][i] = static_cast<float>(attenuation_ * (phased_sum[0] + phased_difference[0]) + low[0]);
        output[1][i] = static_cast<float>(low[1] + attenuation_ * (phased_sum[1] - phased_difference[1]));
    }
    if (crosstalk_) crosstalk_->process(output, block_frames_);
    return true;
}

} // namespace thx_interop
