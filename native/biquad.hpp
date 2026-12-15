#pragma once

#include <array>

namespace thx_interop {

struct BiquadCoefficients {
    std::array<double, 3> numerator;
    std::array<double, 3> feedback; // Input multiplier followed by two feedback coefficients.
};

struct BiquadState {
    double recent{};
    double older{};
};

// Standard direct form II. Each lane has independent coefficients and state.
std::array<double, 2> process_biquad_pair(const std::array<BiquadCoefficients, 2>& coefficients,
                                        std::array<BiquadState, 2>& state,
                                        const std::array<double, 2>& input) noexcept;

} // namespace thx_interop
