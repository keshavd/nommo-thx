#include "accelerate_dft.hpp"

#include <stdexcept>

namespace thx_interop {

AccelerateDft::AccelerateDft(std::size_t bins, vDSP_DFT_Direction direction)
    : setup_(nullptr) {
    if (!bins || bins > split_.max_size() / 2) {
        throw std::invalid_argument("invalid DFT length");
    }
    split_.resize(bins * 2);
    setup_ = vDSP_DFT_zop_CreateSetup(nullptr, static_cast<vDSP_Length>(bins), direction);
    if (!setup_) throw std::runtime_error("could not create the Accelerate complex DFT plan");
}

AccelerateDft::~AccelerateDft() {
    vDSP_DFT_DestroySetup(setup_);
}

ComplexDftExecutor AccelerateDft::executor() noexcept {
    return {this, [](void* context, std::span<const float> input, std::span<float> output) noexcept {
        return static_cast<AccelerateDft*>(context)->transform(input, output);
    }};
}

bool AccelerateDft::transform(std::span<const float> input, std::span<float> output) noexcept {
    if (input.size() != split_.size() || output.size() != split_.size()) return false;
    const auto bins = split_.size() / 2;
    auto* real = split_.data();
    auto* imag = real + bins;
    for (std::size_t i = 0; i < bins; ++i) {
        real[i] = input[2 * i];
        imag[i] = input[2 * i + 1];
    }
    vDSP_DFT_Execute(setup_, real, imag, real, imag);
    for (std::size_t i = 0; i < bins; ++i) {
        output[2 * i] = real[i];
        output[2 * i + 1] = imag[i];
    }
    return true;
}

} // namespace thx_interop
