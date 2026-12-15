#include "crosstalk.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace thx_interop {

StereoCrosstalk::StereoCrosstalk(const CrosstalkTuning& tuning)
    : version_(tuning.version), attenuation_(std::pow(10.0f, tuning.attenuation_db / 20.0f)) {
    if (!tuning.delay_samples || tuning.delay_samples > 48000 || !std::isfinite(attenuation_)) {
        throw std::invalid_argument("invalid crosstalk gain or delay");
    }
    for (const auto& section : tuning.filter) {
        coefficients_.push_back({section, section});
    }
    forward_state_.resize(coefficients_.size());
    feedback_state_.resize(coefficients_.size());
    if (version_ == CrosstalkVersion::v11) {
        second_forward_state_.resize(coefficients_.size());
    }
    forward_delay_.samples.resize(tuning.delay_samples * (version_ == CrosstalkVersion::v11 ? 2 : 1));
    feedback_delay_.samples.resize(tuning.delay_samples - 1);
}

StereoCrosstalk::Pair StereoCrosstalk::Delay::process(Pair input) noexcept {
    if (samples.empty()) return input;
    auto output = samples[next];
    samples[next] = input;
    if (++next == samples.size()) next = 0;
    return output;
}

void StereoCrosstalk::Delay::reset() noexcept {
    std::ranges::fill(samples, Pair{});
    next = 0;
}

void StereoCrosstalk::reset() noexcept {
    std::ranges::fill(forward_state_, std::array<BiquadState, 2>{});
    std::ranges::fill(second_forward_state_, std::array<BiquadState, 2>{});
    std::ranges::fill(feedback_state_, std::array<BiquadState, 2>{});
    forward_delay_.reset();
    feedback_delay_.reset();
    previous_feedback_ = {};
}

StereoCrosstalk::Pair StereoCrosstalk::filter(Pair samples, BiquadStates& state) noexcept {
    for (std::size_t i = 0; i < coefficients_.size(); ++i) {
        samples = process_biquad_pair(coefficients_[i], state[i], samples);
    }
    return samples;
}

void StereoCrosstalk::process(Stereo stereo, std::size_t frames) noexcept {
    const bool v11 = version_ == CrosstalkVersion::v11;
    for (std::size_t i = 0; i < frames; ++i) {
        const Pair input{stereo[0][i], stereo[1][i]};
        Pair forward{};
        if (v11) {
            forward = filter({input[0] * attenuation_ * attenuation_, input[1] * attenuation_ * attenuation_},
                             second_forward_state_);
        } else {
            forward = {input[0] * attenuation_ + 0.0, input[1] * attenuation_ + 0.0};
        }
        forward = forward_delay_.process(filter(forward, forward_state_));
        if (v11) forward = {-forward[0], -forward[1]};

        const Pair output{forward[0] + input[0] + previous_feedback_[1],
                          forward[1] + input[1] + previous_feedback_[0]};
        stereo[0][i] = static_cast<float>(output[0]);
        stereo[1][i] = static_cast<float>(output[1]);
        const auto feedback = feedback_delay_.process(
            filter({output[0] * attenuation_, output[1] * attenuation_}, feedback_state_));
        previous_feedback_ = {-feedback[0], -feedback[1]};
    }
}

} // namespace thx_interop
