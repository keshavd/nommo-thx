#include "biquad.hpp"

#if defined(__aarch64__) || defined(__arm64__)
#include <arm_neon.h>
#endif

namespace thx_interop {

std::array<double, 2> process_biquad_pair(const std::array<BiquadCoefficients, 2>& coefficients,
                                        std::array<BiquadState, 2>& state,
                                        const std::array<double, 2>& input) noexcept {
    std::array<double, 2> output{};
#if defined(__aarch64__) || defined(__arm64__)
    const auto lanes = [](double left, double right) {
        const double data[]{left, right};
        return vld1q_f64(data);
    };
    const auto feedback = [&](std::size_t index) {
        return lanes(coefficients[0].feedback[index], coefficients[1].feedback[index]);
    };
    const auto numerator = [&](std::size_t index) {
        return lanes(coefficients[0].numerator[index], coefficients[1].numerator[index]);
    };
    const auto recent = lanes(state[0].recent, state[1].recent);
    const auto older = lanes(state[0].older, state[1].older);
    const auto scaled_input = vmulq_f64(vld1q_f64(input.data()), feedback(0));
    const auto next = vsubq_f64(vsubq_f64(scaled_input, vmulq_f64(recent, feedback(1))),
                                vmulq_f64(older, feedback(2)));
    const auto first_terms = vaddq_f64(vmulq_f64(recent, numerator(1)), vmulq_f64(next, numerator(0)));
    vst1q_f64(output.data(), vaddq_f64(first_terms, vmulq_f64(older, numerator(2))));
    state[0] = {vgetq_lane_f64(next, 0), state[0].recent};
    state[1] = {vgetq_lane_f64(next, 1), state[1].recent};
#else
    for (std::size_t lane = 0; lane < state.size(); ++lane) {
        const auto& [b, a] = coefficients[lane];
        auto& [recent, older] = state[lane];
        const double next = (input[lane] * a[0] - recent * a[1]) - older * a[2];
        output[lane] = (recent * b[1] + next * b[0]) + older * b[2];
        older = recent;
        recent = next;
    }
#endif
    return output;
}

} // namespace thx_interop
