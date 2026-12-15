#include "vsimpl.hpp"

#include "spectrum.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace thx_interop {

namespace {

constexpr auto block = VsImpl2019Cached::block_frames;
constexpr std::size_t spectrum_size = 4 * block;

class AssetReader {
public:
    explicit AssetReader(const ProfileSource& profile, std::string_view name) {
        const auto match = std::ranges::find(profile.assets, name, &ProfileAsset::name);
        if (match == profile.assets.end()) throw std::invalid_argument("missing VSImpl2019 asset");
        bytes_ = match->bytes;
    }

    std::span<const std::byte> take(std::size_t count) {
        if (count > bytes_.size()) throw std::invalid_argument("truncated VSImpl2019 asset");
        const auto data = bytes_.first(count);
        bytes_ = bytes_.subspan(count);
        return data;
    }

    template <typename T>
    T read() {
        static_assert(std::endian::native == std::endian::little);
        const auto data = take(sizeof(T));
        T value;
        std::memcpy(&value, data.data(), sizeof(T));
        return value;
    }

    template <typename T>
    std::vector<T> array(std::size_t count) {
        const auto data = take(count * sizeof(T));
        std::vector<T> values(count);
        if (count) std::memcpy(values.data(), data.data(), data.size());
        return values;
    }

    void require_end() const {
        if (!bytes_.empty()) throw std::invalid_argument("unexpected VSImpl2019 asset suffix");
    }

private:
    std::span<const std::byte> bytes_;
};

using Rotation = std::array<std::array<double, 3>, 3>;

std::array<double, 3> listener_vector(const Rotation& r, const std::array<float, 3>& p) noexcept {
    const auto x = static_cast<double>(p[0]);
    const auto y = static_cast<double>(p[1]);
    const auto z = static_cast<double>(p[2]);
    return {
        (r[2][2] * r[1][1] - r[1][2] * r[2][1]) * x +
        (r[0][2] * r[2][1] - r[2][2] * r[0][1]) * y +
        (r[1][2] * r[0][1] - r[0][2] * r[1][1]) * z,
        (r[1][2] * r[2][0] - r[2][2] * r[1][0]) * x +
        (r[2][2] * r[0][0] - r[0][2] * r[2][0]) * y +
        (r[0][2] * r[1][0] - r[1][2] * r[0][0]) * z,
        (r[2][1] * r[1][0] - r[1][1] * r[2][0]) * x +
        (r[0][1] * r[2][0] - r[2][1] * r[0][0]) * y +
        (r[1][1] * r[0][0] - r[0][1] * r[1][0]) * z};
}

} // namespace

VsImpl2019Cached::VsImpl2019Cached(const ProfileSource& profile, std::uint32_t cicp,
                                 ComplexDftExecutor forward, ComplexDftExecutor inverse)
    : forward_(forward), inverse_(inverse) {
    const auto channels = cicp == 12 ? 8U : cicp;
    if ((cicp != 2 && cicp != 6 && cicp != 12) || !forward.execute || !inverse.execute) {
        throw std::invalid_argument("unsupported cached VSImpl2019 format");
    }
    AssetReader directions(profile, vsimpl_directions_asset), filters(profile, vsimpl_filters_asset);
    constexpr std::array<std::uint32_t, 3> dimensions{836, 256, 6};
    if (directions.read<std::array<std::uint32_t, 3>>() != dimensions ||
        filters.read<std::array<std::uint32_t, 3>>() != dimensions) {
        throw std::invalid_argument("unexpected cached HRTF dimensions");
    }
    const auto candidates = directions.array<std::uint16_t>(360 * 180 * dimensions[2]);
    const auto elevation = directions.array<double>(dimensions[0]);
    const auto azimuth = directions.array<double>(dimensions[0]);
    grid_.emplace(dimensions[2], candidates, elevation, azimuth);
    const auto queries = directions.read<std::uint32_t>();
    if (queries > 65536) throw std::invalid_argument("unexpected HRTF reference query count");
    directions.take(queries * (3 * sizeof(double) + sizeof(std::uint32_t)));
    directions.require_end();
    std::vector<float> packed(spectrum_size);
    filters_.reserve(dimensions[0]);
    for (std::uint32_t i = 0; i < dimensions[0]; ++i) {
        const auto left = filters.array<float>(dimensions[1]);
        const auto right = filters.array<float>(dimensions[1]);
        filters.take(spectrum_size * sizeof(float)); // Original reference spectrum for the differential probe.
        auto& spectrum = filters_.emplace_back(spectrum_size);
        if (!pack_cached_hrtf_partition(left, right, 0, packed) || !forward_.execute(forward_.context, packed, spectrum) ||
            !std::ranges::all_of(spectrum, [](float value) { return std::isfinite(value); })) {
            throw std::invalid_argument("could not prepare VSImpl2019 HRTF spectra");
        }
    }
    filters.require_end();

    AssetReader room(profile, vsimpl_room_asset);
    constexpr std::array<char, 8> signature{'T','H','X','R','O','O','M','1'};
    if (room.read<std::array<char, 8>>() != signature || room.read<std::uint32_t>() != block ||
        room.read<std::uint32_t>() != sample_rate || room.read<std::uint32_t>() != cicp ||
        room.read<std::uint32_t>() != channels) throw std::invalid_argument("invalid VSImpl2019 room format");
    const auto depth = room.read<std::uint32_t>();
    const auto partitions = room.read<std::uint32_t>();
    room_spectral_gain_ = room.read<float>();
    room_output_gain_ = room.read<float>();
    if (depth == 0 || depth > 1024 || partitions == 0 || partitions > depth || !std::isfinite(room_spectral_gain_) ||
        !std::isfinite(room_output_gain_)) throw std::invalid_argument("invalid VSImpl2019 room cache");

    emitters_.reserve(channels);
    direct_.reserve(channels);
    for (std::size_t i = 0; i < channels; ++i) {
        Emitter emitter{room.read<float>(), room.read<std::array<float, 3>>()};
        if (!std::isfinite(emitter.gain)) throw std::invalid_argument("invalid VSImpl2019 emitter gain");
        emitters_.push_back(emitter);
        direct_.emplace_back(block, forward_, inverse_);
    }
    room_.reserve(partitions);
    std::size_t previous = depth;
    for (std::uint32_t i = 0; i < partitions; ++i) {
        const auto lag = room.read<std::uint32_t>();
        if (lag >= previous) throw std::invalid_argument("invalid VSImpl2019 partition order");
        auto coefficients = room.array<float>(spectrum_size);
        if (!std::ranges::all_of(coefficients, [](float value) { return std::isfinite(value); })) {
            throw std::invalid_argument("nonfinite VSImpl2019 room coefficients");
        }
        room_.push_back({lag, std::move(coefficients)});
        previous = lag;
    }
    room.require_end();

    if (!set_head_rotation({0.0f, 0.0f, 0.0f, 1.0f})) throw std::invalid_argument("invalid VSImpl2019 emitter position");
    for (auto* buffer : {&previous_mono_, &mono_, &direct_pcm_[0], &direct_pcm_[1]}) buffer->resize(block);
    for (auto* buffer : {&time_, &accumulated_, &inverse_time_}) buffer->resize(spectrum_size);
    history_.resize(depth, std::vector<float>(spectrum_size));
}

BlockFormat VsImpl2019Cached::format() const noexcept { return {sample_rate, block, emitters_.size()}; }

std::size_t VsImpl2019Cached::maximum_tail_frames() const noexcept {
    // The last active lag can still read a spectrum spanning two blocks.
    return (room_.front().lag + 2) * block;
}

void VsImpl2019Cached::reset() noexcept {
    std::ranges::fill(previous_mono_, 0.0f);
    for (auto& block_spectrum : history_) std::ranges::fill(block_spectrum, 0.0f);
    for (auto& source : direct_) source.reset();
    cursor_ = 0;
}

bool VsImpl2019Cached::set_head_rotation(std::array<float, 4> quaternion) noexcept {
    const auto [x, y, z, w] = quaternion;
    const auto yaw_product = x * y + z * w;
    const auto squares = y * y + z * z;
    const auto pitch_product = x * z - y * w;
    const auto yaw = std::atan2(yaw_product + yaw_product, 1.0f - (squares + squares));
    const auto pitch = std::asin(pitch_product + pitch_product);
    if (!std::isfinite(yaw) || !std::isfinite(pitch)) return false;

    // The quaternion entry point uses yaw in the first and third angle slots.
    const auto a = std::cos(static_cast<double>(yaw)), b = std::sin(static_cast<double>(yaw));
    const auto c = std::cos(static_cast<double>(pitch)), d = std::sin(static_cast<double>(pitch));
    const Rotation r{{{a * c, d * a * b - a * b, a * d * a + b * b},
                      {b * c, b * d * b + a * a, b * d * a - b * a},
                      {-d, b * c, a * c}}};
    std::array<std::size_t, 8> selected{};
    for (std::size_t i = 0; i < emitters_.size(); ++i) {
        const auto direction = grid_->select(listener_vector(r, emitters_[i].position));
        if (!direction) return false;
        selected[i] = *direction;
    }
    for (std::size_t i = 0; i < emitters_.size(); ++i) emitters_[i].direction = selected[i];
    return true;
}

bool VsImpl2019Cached::render_room(Stereo output) noexcept {
    for (std::size_t i = 0; i < block; ++i) {
        time_[2 * i] = previous_mono_[i];
        time_[2 * (block + i)] = mono_[i];
    }
    if (!forward_.execute(forward_.context, time_, history_[cursor_])) return false;
    std::ranges::fill(accumulated_, 0.0f);
    for (const auto& partition : room_) {
        const auto past = (cursor_ + history_.size() - partition.lag) % history_.size();
        accumulate_conjugate_product(history_[past], partition.spectrum, accumulated_);
    }
    for (auto& sample : accumulated_) sample = room_spectral_gain_ * sample;
    if (!inverse_.execute(inverse_.context, accumulated_, inverse_time_)) return false;
    for (std::size_t i = 0; i < block; ++i) {
        output[0][i] = room_output_gain_ * inverse_time_[2 * (block + i)] / (2 * block);
        output[1][i] = -(room_output_gain_ * inverse_time_[2 * (block + i) + 1]) / (2 * block);
    }
    cursor_ = (cursor_ + 1) % history_.size();
    previous_mono_.swap(mono_);
    return true;
}

bool VsImpl2019Cached::process(std::span<const float* const> input, Stereo output) noexcept {
    if (input.size() != emitters_.size() || !output[0] || !output[1] ||
        std::ranges::any_of(input, [](const float* channel) { return channel == nullptr; })) return false;
    std::ranges::fill(mono_, 0.0f);
    for (std::size_t channel = 0; channel < input.size(); ++channel) {
        const auto gain = emitters_[channel].gain;
        if (gain == 0.0f) continue;
        for (std::size_t i = 0; i < block; ++i) mono_[i] = input[channel][i] * gain + mono_[i];
    }
    if (!render_room(output)) return false;
    for (std::size_t channel = 0; channel < input.size(); ++channel) {
        const auto& emitter = emitters_[channel];
        if (emitter.gain == 0.0f) continue;
        if (!direct_[channel].render({input[channel], block}, filters_[emitter.direction], 1.0f, 0,
                                     direct_pcm_[0], direct_pcm_[1])) return false;
        for (std::size_t ear = 0; ear < output.size(); ++ear) {
            for (std::size_t i = 0; i < block; ++i) output[ear][i] = emitter.gain * direct_pcm_[ear][i] + output[ear][i];
        }
    }
    return true;
}

} // namespace thx_interop
