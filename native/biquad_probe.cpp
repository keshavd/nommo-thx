#include "biquad.hpp"

#include <cstdio>

using namespace thx_interop;

int main() {
    std::array<BiquadCoefficients, 2> coefficients{};
    for (auto& section : coefficients) {
        if (std::fread(section.numerator.data(), sizeof(double), 3, stdin) != 3 ||
            std::fread(section.feedback.data(), sizeof(double), 3, stdin) != 3) {
            return 1;
        }
    }
    std::array<BiquadState, 2> state{};
    std::array<double, 2> input{};
    std::size_t read = 0;
    while ((read = std::fread(input.data(), 1, sizeof(input), stdin)) == sizeof(input)) {
        const auto output = process_biquad_pair(coefficients, state, input);
        const std::array result{output[0], output[1], state[0].recent, state[0].older,
                               state[1].recent, state[1].older};
        if (std::fwrite(result.data(), sizeof(double), result.size(), stdout) != result.size()) {
            return 1;
        }
    }
    return read || std::ferror(stdin) || std::fflush(stdout) != 0;
}
