#include "spectrum.hpp"

#include <cassert>

#if defined(__aarch64__) || defined(__arm64__)
#include <arm_neon.h>
#endif

namespace thx_interop {

void accumulate_conjugate_product(std::span<const float> signal, std::span<const float> filter,
                                  std::span<float> accumulator) noexcept {
    assert(signal.size() == filter.size() && filter.size() == accumulator.size() && signal.size() % 2 == 0);
    std::size_t offset = 0;
#if defined(__aarch64__) || defined(__arm64__)
    for (; signal.size() - offset >= 8; offset += 8) {
        const auto x = vld2q_f32(signal.data() + offset);
        const auto h = vld2q_f32(filter.data() + offset);
        auto sum = vld2q_f32(accumulator.data() + offset);
        const auto real = vaddq_f32(vmulq_f32(h.val[1], x.val[1]), vmulq_f32(h.val[0], x.val[0]));
        const auto imag = vsubq_f32(vmulq_f32(h.val[0], x.val[1]), vmulq_f32(h.val[1], x.val[0]));
        sum.val[0] = vaddq_f32(real, sum.val[0]);
        sum.val[1] = vaddq_f32(imag, sum.val[1]);
        vst2q_f32(accumulator.data() + offset, sum);
    }
#endif
    for (; offset < signal.size(); offset += 2) {
        const float real = filter[offset + 1] * signal[offset + 1] + filter[offset] * signal[offset];
        const float imag = filter[offset] * signal[offset + 1] - filter[offset + 1] * signal[offset];
        accumulator[offset] = real + accumulator[offset];
        accumulator[offset + 1] = imag + accumulator[offset + 1];
    }
}

} // namespace thx_interop
