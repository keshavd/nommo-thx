#pragma once

#include "render_bridge.hpp"

namespace thx_interop {

// Prepared locally from the corresponding licensed signal-flow files. Pass one
// asset with this name and keep the original profile alongside it for provenance.
inline constexpr std::string_view speaker_tuning_asset = "speaker-tuning";

std::unique_ptr<SpatialCore> open_speaker_core(const ProfileSource& profile,
    std::uint32_t sample_rate, std::uint32_t input_cicp, std::uint32_t listening_mode,
    std::size_t block_frames);

} // namespace thx_interop
