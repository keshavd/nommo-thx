#include "accelerate_dft.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: accelerate_dft_probe ORIGINAL_DFT_REFERENCE MAX_ABSOLUTE_ERROR\n";
        return 1;
    }
    char* end = nullptr;
    const double limit = std::strtod(argv[2], &end);
    if (end == argv[2] || *end || !std::isfinite(limit) || limit < 0) return 1;
    constexpr std::size_t bins = 1024;
    std::ifstream file(argv[1], std::ios::binary);
    std::array<float, bins * 2> input{}, expected{}, actual{};
    file.read(reinterpret_cast<char*>(input.data()), sizeof(input));
    for (const auto direction : {vDSP_DFT_FORWARD, vDSP_DFT_INVERSE}) {
        file.read(reinterpret_cast<char*>(expected.data()), sizeof(expected));
        if (!file) return 1;
        thx_interop::AccelerateDft dft(bins, direction);
        if (!dft.transform(input, actual)) return 1;
        double peak = 0.0;
        for (std::size_t i = 0; i < actual.size(); ++i) {
            if (!std::isfinite(actual[i]) || !std::isfinite(expected[i])) return 1;
            peak = std::max(peak, std::abs(static_cast<double>(actual[i]) - expected[i]));
        }
        std::cout << (direction == vDSP_DFT_FORWARD ? "forward" : "inverse") << ' ' << peak << '\n';
        if (peak > limit) return 2;
    }
    return file.peek() == std::char_traits<char>::eof() ? 0 : 1;
}
