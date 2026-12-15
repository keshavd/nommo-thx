#include "speaker_profile.hpp"
#include "width_expansion.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace thx_interop {

namespace {

template<class T>
void read(std::span<const std::byte>& bytes, T& value) {
    static_assert(std::endian::native == std::endian::little);
    if (bytes.size() < sizeof(T)) throw std::invalid_argument("truncated speaker tuning asset");
    std::memcpy(&value, bytes.data(), sizeof(T));
    bytes = bytes.subspan(sizeof(T));
}

void read_section(std::span<const std::byte>& bytes, BiquadCoefficients& section) {
    read(bytes, section.numerator);
    read(bytes, section.feedback);
    const auto finite = [](double coefficient) { return std::isfinite(coefficient); };
    if (section.feedback[0] != 1.0 || !std::ranges::all_of(section.numerator, finite) ||
        !std::ranges::all_of(section.feedback, finite)) {
        throw std::invalid_argument("invalid normalized speaker section");
    }
}

} // namespace

std::unique_ptr<SpatialCore> open_speaker_core(const ProfileSource& profile,
    std::uint32_t sample_rate, std::uint32_t input_cicp, std::uint32_t listening_mode,
    std::size_t block_frames) {
    if (sample_rate != 48000 || input_cicp != 2 || listening_mode < 13 || listening_mode > 15) {
        throw std::invalid_argument("speaker core requires 48 kHz stereo and listening mode 13, 14 or 15");
    }
    auto asset = std::ranges::find(profile.assets, speaker_tuning_asset, &ProfileAsset::name);
    if (asset == profile.assets.end()) throw std::invalid_argument("speaker tuning asset is missing");
    auto bytes = asset->bytes;
    WidthTuning width{};
    read(bytes, width.attenuation_magnitude);
    for (auto& section : width.low_pass) read_section(bytes, section);
    for (auto& section : width.high_pass) read_section(bytes, section);
    for (auto& pair : width.phase) {
        for (auto& section : pair) read_section(bytes, section);
    }

    std::optional<CrosstalkTuning> crosstalk;
    if (listening_mode != 13) {
        std::uint32_t version{}, delay{}, sections{};
        float attenuation_db{};
        read(bytes, version);
        read(bytes, attenuation_db);
        read(bytes, delay);
        read(bytes, sections);
        if (version != (listening_mode == 14 ? 11U : 9U) || sections > bytes.size() / (sizeof(double) * 6)) {
            throw std::invalid_argument("speaker tuning asset does not match the crosstalk mode");
        }
        crosstalk.emplace(CrosstalkTuning{
            version == 9 ? CrosstalkVersion::v9 : CrosstalkVersion::v11, attenuation_db, delay, {}});
        crosstalk->filter.resize(sections);
        for (auto& section : crosstalk->filter) read_section(bytes, section);
    }
    if (!bytes.empty()) throw std::invalid_argument("unexpected trailing speaker tuning data");
    return std::make_unique<WidthExpansionCore>(block_frames, width, crosstalk);
}

} // namespace thx_interop
