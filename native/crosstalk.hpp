#pragma once

#include "biquad.hpp"
#include "render_bridge.hpp"

namespace thx_interop {

enum class CrosstalkVersion { v9, v11 };

struct CrosstalkTuning {
    CrosstalkVersion version;
    float attenuation_db;
    std::size_t delay_samples;
    std::vector<BiquadCoefficients> filter;
};

class StereoCrosstalk {
public:
    explicit StereoCrosstalk(const CrosstalkTuning& tuning);
    void reset() noexcept;
    void process(Stereo stereo, std::size_t frames) noexcept;

private:
    using Pair = std::array<double, 2>;

    struct Delay {
        std::vector<Pair> samples;
        std::size_t next{};
        Pair process(Pair input) noexcept;
        void reset() noexcept;
    };

    using BiquadStates = std::vector<std::array<BiquadState, 2>>;
    Pair filter(Pair samples, BiquadStates& state) noexcept;

    CrosstalkVersion version_;
    double attenuation_;
    std::vector<std::array<BiquadCoefficients, 2>> coefficients_;
    BiquadStates forward_state_, second_forward_state_, feedback_state_;
    Delay forward_delay_, feedback_delay_;
    Pair previous_feedback_{};
};

} // namespace thx_interop
