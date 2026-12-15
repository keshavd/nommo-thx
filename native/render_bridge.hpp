#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace thx_interop {

struct ProfileAsset {
    std::string_view name;
    std::span<const std::byte> bytes;
};

struct ProfileSource {
    std::span<const std::byte> signal_flow_json;
    std::span<const ProfileAsset> assets;
    std::optional<std::uint16_t> usb_vendor;
    std::optional<std::uint16_t> usb_product;
};

struct BlockFormat {
    std::uint32_t sample_rate;
    std::size_t frames;
    std::size_t input_channels;
};

using Stereo = std::array<float*, 2>;

class SpatialCore {
public:
    virtual ~SpatialCore() = default;
    virtual BlockFormat format() const noexcept = 0;

    // The initialized backend consumes one complete block per call. These
    // functions must be safe to call on the audio thread and must own their state.
    virtual void reset() noexcept = 0;
    virtual bool process(std::span<const float* const> input, Stereo output) noexcept = 0;
};

// Call on the control thread. Profile and asset views need only live through
// this call. A backend owns any copies it needs afterward.
using OpenSpatialCore = std::unique_ptr<SpatialCore> (*)(const ProfileSource&,
    std::uint32_t sample_rate, std::uint32_t input_cicp, std::uint32_t listening_mode,
    std::size_t block_frames);

class RenderBridge {
public:
    explicit RenderBridge(std::unique_ptr<SpatialCore> core);
    BlockFormat format() const noexcept { return format_; }
    std::size_t latency_frames() const noexcept { return format_.frames; }
    void reset() noexcept;

    // Buffers hold `frames` samples and must not alias. An engine error stops
    // rendering and clears the current output until the host calls reset.
    bool render(std::size_t frames, std::span<const float* const> input, Stereo output) noexcept;

private:
    std::unique_ptr<SpatialCore> core_;
    BlockFormat format_{};
    std::vector<float> input_block_;
    std::vector<const float*> input_planes_;
    std::array<std::vector<float>, 2> output_block_;
    std::size_t cursor_{};
    bool failed_{};
};

} // namespace thx_interop
