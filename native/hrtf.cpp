#include "hrtf.hpp"

#include "spectrum.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace thx_interop {

namespace {

constexpr std::size_t azimuth_cells = 360;
constexpr std::size_t elevation_cells = 180;
constexpr double pi = std::numbers::pi_v<double>;

std::array<double, 3> comparison_point(double elevation, double azimuth) noexcept {
    const auto elevation_radians = elevation / 180.0 * pi;
    const auto projection = std::cos(elevation_radians);
    // The recovered distance metric uses different azimuth scales on its two axes.
    return {std::sin(azimuth / 180.0 * pi) * projection, std::sin(elevation_radians),
            std::cos(azimuth / 180.8 * pi) * projection};
}

} // namespace

HrtfDirectionGrid::HrtfDirectionGrid(std::size_t candidates_per_cell, std::span<const std::uint16_t> candidates,
                                     std::span<const double> elevation, std::span<const double> azimuth)
    : candidates_per_cell_(candidates_per_cell) {
    if (candidates_per_cell == 0 || candidates_per_cell > 16 ||
        candidates.size() != azimuth_cells * elevation_cells * candidates_per_cell ||
        elevation.empty() || elevation.size() != azimuth.size() ||
        std::ranges::any_of(candidates, [&](auto index) { return index >= elevation.size(); })) {
        throw std::invalid_argument("invalid HRTF direction grid");
    }
    directions_.reserve(elevation.size());
    for (std::size_t index = 0; index < elevation.size(); ++index) {
        if (!std::isfinite(elevation[index]) || !std::isfinite(azimuth[index])) {
            throw std::invalid_argument("nonfinite HRTF direction");
        }
        directions_.push_back(comparison_point(elevation[index], azimuth[index]));
    }
    candidates_.assign(candidates.begin(), candidates.end());
}

std::optional<std::size_t> HrtfDirectionGrid::select(std::array<double, 3> source) const noexcept {
    const auto x = source[0];
    const auto y = -source[1];
    const auto z = -source[2];
    const auto horizontal = std::sqrt(y * y + x * x);
    const auto radius = std::sqrt(z * z + horizontal * horizontal);
    if (!std::isfinite(radius)) return std::nullopt;

    const auto elevation = radius > 2.77556e-14 ? std::asin(z / radius) / pi * 180.0 : 0.0;
    auto azimuth = radius > 0.0 && horizontal / radius > 1e-7 ? std::asin(x / horizontal) : 0.0;
    if (y < 0.0) azimuth = pi - azimuth;
    if (azimuth < 0.0) azimuth += pi * 2.0;
    azimuth = azimuth / pi * 180.0;
    if (!(azimuth >= 0.0 && azimuth <= 360.0 && elevation >= -90.0 && elevation <= 90.0)) {
        return std::nullopt;
    }

    const auto a = std::min(static_cast<std::size_t>(azimuth), azimuth_cells - 1);
    const auto e = std::min(static_cast<std::size_t>(elevation + 90.0), elevation_cells - 1);
    const auto cell = (a * elevation_cells + e) * candidates_per_cell_;
    const auto point = comparison_point(elevation, azimuth);
    auto minimum = std::numeric_limits<double>::infinity();
    auto selected = candidates_[cell];
    for (const auto candidate : std::span{candidates_}.subspan(cell, candidates_per_cell_)) {
        const auto& direction = directions_[candidate];
        const auto dx = direction[0] - point[0];
        const auto dy = direction[1] - point[1];
        const auto dz = direction[2] - point[2];
        const auto distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance < minimum) {
            selected = candidate;
            minimum = distance;
        }
    }
    return selected;
}

bool pack_cached_hrtf_partition(std::span<const float> left, std::span<const float> right,
                                std::size_t partition, std::span<float> interleaved) noexcept {
    if (left.empty() || left.size() != right.size() || interleaved.empty() || interleaved.size() % 4 != 0) {
        return false;
    }
    const auto block = interleaved.size() / 4;
    const auto parts = std::max(std::size_t{1}, left.size() / block);
    if (partition >= parts || (left.size() >= block && left.size() % block != 0)) return false;
    std::ranges::fill(interleaved, 0.0f);
    const auto end = (parts - partition) * block;
    for (std::size_t i = 0; i < block; ++i) {
        const auto tap = end - 1 - i;
        if (tap < left.size()) {
            interleaved[2 * (block + i)] = left[tap];
            interleaved[2 * (block + i) + 1] = right[tap];
        }
    }
    return true;
}

DirectHrtfSource::DirectHrtfSource(std::size_t block_frames, ComplexDftExecutor forward, ComplexDftExecutor inverse)
    : block_frames_(block_frames), forward_(forward), inverse_(inverse) {
    if (!block_frames || block_frames > signal_.max_size() / 4 || !forward.execute || !inverse.execute) {
        throw std::invalid_argument("invalid direct HRTF source configuration");
    }
    previous_input_.resize(block_frames);
    for (auto* buffer : {&previous_filter_, &signal_, &signal_spectrum_, &accumulation_, &current_, &previous_}) {
        buffer->resize(block_frames * 4);
    }
}

void DirectHrtfSource::reset() noexcept {
    std::ranges::fill(previous_input_, 0.0f);
    started_ = false;
}

bool DirectHrtfSource::render(std::span<const float> input, std::span<const float> filter, float gain,
                              std::size_t fade_frames, std::span<float> left, std::span<float> right) noexcept {
    const auto frames = block_frames_;
    if (input.size() != frames || filter.size() != signal_.size() || left.size() != frames ||
        right.size() != frames || fade_frames > frames || !std::isfinite(gain)) return false;

    for (std::size_t i = 0; i < frames; ++i) {
        signal_[2 * i] = previous_input_[i];
        signal_[2 * (frames + i)] = input[i];
    }
    if (!forward_.execute(forward_.context, signal_, signal_spectrum_)) return false;

    const auto correlate = [&](std::span<const float> coefficients, std::vector<float>& output) {
        std::ranges::fill(accumulation_, 0.0f);
        accumulate_conjugate_product(signal_spectrum_, coefficients, accumulation_);
        return inverse_.execute(inverse_.context, accumulation_, output);
    };
    if (!correlate(filter, current_)) return false;
    const auto fade = started_ ? fade_frames : 0;
    if (fade && !correlate(previous_filter_, previous_)) return false;

    std::ranges::copy(input, previous_input_.begin());
    std::ranges::copy(filter, previous_filter_.begin());
    const auto bins = static_cast<float>(2 * frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const auto index = 2 * (frames + i);
        if (i < fade) {
            const auto fraction = static_cast<float>(i) / static_cast<float>(fade);
            const auto old_gain = (1.0f - fraction) * previous_gain_;
            const auto new_gain = fraction * gain;
            left[i] = (old_gain * previous_[index] + new_gain * current_[index]) / bins;
            right[i] = -(old_gain * previous_[index + 1] + new_gain * current_[index + 1]) / bins;
        } else {
            left[i] = gain * current_[index] / bins;
            right[i] = -(gain * current_[index + 1]) / bins;
        }
    }
    previous_gain_ = gain;
    started_ = true;
    return true;
}

} // namespace thx_interop
