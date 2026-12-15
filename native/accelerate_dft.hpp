#pragma once

#include "hrtf.hpp"

#include <Accelerate/Accelerate.h>

#include <cstddef>
#include <span>
#include <vector>

namespace thx_interop {

// The recovered renderer uses unnormalized complex transforms. The caller
// applies the 1/N inverse scaling at the same point as its convolution path.
class AccelerateDft {
public:
    AccelerateDft(std::size_t bins, vDSP_DFT_Direction direction);
    ~AccelerateDft();
    AccelerateDft(const AccelerateDft&) = delete;
    AccelerateDft& operator=(const AccelerateDft&) = delete;

    // Input and output are interleaved real and imaginary lanes, 2*bins floats.
    bool transform(std::span<const float> input, std::span<float> output) noexcept;
    ComplexDftExecutor executor() noexcept;

private:
    std::vector<float> split_;
    vDSP_DFT_Setup setup_;
};

} // namespace thx_interop
