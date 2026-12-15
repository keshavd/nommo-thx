#pragma once

#include <span>

namespace thx_interop {

// Each complex bin is stored as two consecutive floats, real followed by
// imaginary. The spans must be distinct and have the same even length.
void accumulate_conjugate_product(std::span<const float> signal, std::span<const float> filter,
                                  std::span<float> accumulator) noexcept;

} // namespace thx_interop
