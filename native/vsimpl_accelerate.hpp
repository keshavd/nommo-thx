#pragma once

#include "accelerate_dft.hpp"
#include "vsimpl.hpp"

namespace thx_interop {

class AccelerateVsImpl2019 final : public SpatialCore {
public:
    AccelerateVsImpl2019(const ProfileSource& profile, std::uint32_t cicp);

    BlockFormat format() const noexcept override { return core_.format(); }
    std::size_t maximum_tail_frames() const noexcept { return core_.maximum_tail_frames(); }
    void reset() noexcept override { core_.reset(); }
    bool process(std::span<const float* const> input, Stereo output) noexcept override {
        return core_.process(input, output);
    }
    bool set_head_rotation(std::array<float, 4> quaternion) noexcept {
        return core_.set_head_rotation(quaternion);
    }

private:
    AccelerateDft forward_;
    AccelerateDft inverse_;
    VsImpl2019Cached core_;
};

std::unique_ptr<SpatialCore> open_accelerate_vsimpl2019(const ProfileSource& profile,
    std::uint32_t sample_rate, std::uint32_t input_cicp, std::uint32_t listening_mode,
    std::size_t block_frames);

} // namespace thx_interop
