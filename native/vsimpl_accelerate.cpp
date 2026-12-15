#include "vsimpl_accelerate.hpp"

#include <stdexcept>

namespace thx_interop {

AccelerateVsImpl2019::AccelerateVsImpl2019(const ProfileSource& profile, std::uint32_t cicp)
    : forward_(2 * VsImpl2019Cached::block_frames, vDSP_DFT_FORWARD),
      inverse_(2 * VsImpl2019Cached::block_frames, vDSP_DFT_INVERSE),
      core_(profile, cicp, forward_.executor(), inverse_.executor()) {}

std::unique_ptr<SpatialCore> open_accelerate_vsimpl2019(const ProfileSource& profile,
    std::uint32_t sample_rate, std::uint32_t input_cicp, std::uint32_t listening_mode,
    std::size_t block_frames) {
    if (sample_rate != VsImpl2019Cached::sample_rate || block_frames != VsImpl2019Cached::block_frames ||
        listening_mode != 11) throw std::invalid_argument("unsupported cached VSImpl2019 format");
    return std::make_unique<AccelerateVsImpl2019>(profile, input_cicp);
}

} // namespace thx_interop
