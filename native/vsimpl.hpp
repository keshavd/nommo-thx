#pragma once

#include "hrtf.hpp"
#include "render_bridge.hpp"

namespace thx_interop {

inline constexpr std::string_view vsimpl_directions_asset = "hrtf-directions";
inline constexpr std::string_view vsimpl_filters_asset = "hrtf-taps";
inline constexpr std::string_view vsimpl_room_asset = "room-cache";

// The cached, non-upmix VSImpl2019 path at 48 kHz with 512-frame blocks.
// Input planes use the CICP speaker order specified by the local room asset.
class VsImpl2019Cached final : public SpatialCore {
public:
    static constexpr std::uint32_t sample_rate = 48000;
    static constexpr std::size_t block_frames = 512;

    VsImpl2019Cached(const ProfileSource& profile, std::uint32_t cicp,
                    ComplexDftExecutor forward, ComplexDftExecutor inverse);

    BlockFormat format() const noexcept override;
    std::size_t maximum_tail_frames() const noexcept;
    void reset() noexcept override;
    bool process(std::span<const float* const> input, Stereo output) noexcept override;
    // Call between process blocks on the rendering thread, or while rendering is stopped.
    bool set_head_rotation(std::array<float, 4> quaternion) noexcept;

private:
    struct Emitter {
        float gain;
        std::array<float, 3> position;
        std::size_t direction{};
    };
    struct RoomPartition {
        std::size_t lag;
        std::vector<float> spectrum;
    };

    bool render_room(Stereo output) noexcept;

    std::optional<HrtfDirectionGrid> grid_;
    std::vector<std::vector<float>> filters_;
    std::vector<Emitter> emitters_;
    std::vector<DirectHrtfSource> direct_;
    std::vector<RoomPartition> room_;
    ComplexDftExecutor forward_, inverse_;
    float room_spectral_gain_{}, room_output_gain_{};
    std::vector<float> previous_mono_, mono_, time_, accumulated_, inverse_time_;
    std::array<std::vector<float>, 2> direct_pcm_;
    std::vector<std::vector<float>> history_;
    std::size_t cursor_{};
};

} // namespace thx_interop
