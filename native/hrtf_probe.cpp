#include "hrtf.hpp"
#include "vsimpl.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#ifdef __APPLE__
#include "vsimpl_accelerate.hpp"
#else
extern "C" {
void* fftwf_plan_dft_1d(int bins, float (*input)[2], float (*output)[2], int sign, unsigned flags);
void fftwf_execute(const void* plan);
void fftwf_destroy_plan(void* plan);
}
#endif

namespace {

constexpr auto frames = thx_interop::VsImpl2019Cached::block_frames;
constexpr std::size_t spectrum_size = frames * 4;
using Spectrum = std::array<float, spectrum_size>;
using Block = std::array<float, frames>;

class ProbeTransform {
public:
    explicit ProbeTransform(bool forward)
#ifdef __APPLE__
        : transform_(2 * frames, forward ? vDSP_DFT_FORWARD : vDSP_DFT_INVERSE) {}
#else
        : transform_(fftwf_plan_dft_1d(2 * frames, reinterpret_cast<float (*)[2]>(input_.data()),
                     reinterpret_cast<float (*)[2]>(output_.data()), forward ? -1 : 1, 64)) {
        if (!transform_) throw std::runtime_error("FFTW could not prepare the test transform");
    }

    ~ProbeTransform() { fftwf_destroy_plan(transform_); }
#endif
    ProbeTransform(const ProbeTransform&) = delete;
    ProbeTransform& operator=(const ProbeTransform&) = delete;

    thx_interop::ComplexDftExecutor executor() noexcept {
        return {this, [](void* context, std::span<const float> input, std::span<float> output) noexcept {
            return static_cast<ProbeTransform*>(context)->execute(input, output);
        }};
    }

    bool execute(std::span<const float> input, std::span<float> output) noexcept {
        if (input.size() != spectrum_size || output.size() != spectrum_size) return false;
#ifdef __APPLE__
        return transform_.transform(input, output);
#else
        std::ranges::copy(input, input_.begin());
        fftwf_execute(transform_);
        std::ranges::copy(output_, output.begin());
        return true;
#endif
    }

private:
#ifdef __APPLE__
    thx_interop::AccelerateDft transform_;
#else
    Spectrum input_{}, output_{};
    void* transform_;
#endif
};

template <typename T>
void read(std::istream& file, T& value) {
    file.read(reinterpret_cast<char*>(&value), sizeof(T));
    if (!file) throw std::runtime_error("truncated reference file");
}

template <typename T>
std::vector<T> read_vector(std::istream& file, std::size_t count) {
    std::vector<T> output(count);
    file.read(reinterpret_cast<char*>(output.data()), count * sizeof(T));
    if (!file) throw std::runtime_error("truncated reference array");
    return output;
}

void require_end(std::istream& file) {
    if (file.peek() != std::char_traits<char>::eof()) throw std::runtime_error("unexpected reference data");
}

struct Error {
    double peak{};
    double squares{};
    std::size_t count{};

    void add(std::span<const float> actual, std::span<const float> expected) {
        for (std::size_t i = 0; i < actual.size(); ++i) {
            const double difference = static_cast<double>(actual[i]) - expected[i];
            if (!std::isfinite(difference)) throw std::runtime_error("nonfinite sample in comparison");
            peak = std::max(peak, std::abs(difference));
            squares += difference * difference;
        }
        count += actual.size();
    }

    void report(const char* label) const {
        std::cout << label << " peak=" << peak << " rms=" << std::sqrt(squares / count) << '\n';
    }
};

double tolerance(const char* argument) {
    std::size_t consumed = 0;
    const std::string text(argument);
    const double limit = std::stod(text, &consumed);
    if (!std::isfinite(limit) || limit < 0.0 || consumed != text.size()) {
        throw std::invalid_argument("expected a finite nonnegative tolerance");
    }
    return limit;
}

int compare(char** argv) {
    const double spectrum_limit = tolerance(argv[4]);
    const double pcm_limit = tolerance(argv[5]);
    std::ifstream geometry(argv[1], std::ios::binary), filters(argv[2], std::ios::binary), pcm(argv[3], std::ios::binary);
    std::array<std::uint32_t, 3> dimensions{}, filter_dimensions{};
    read(geometry, dimensions);
    read(filters, filter_dimensions);
    if (dimensions != filter_dimensions || dimensions != std::array<std::uint32_t, 3>{836, 256, 6}) {
        throw std::runtime_error("unexpected reference table dimensions");
    }
    const auto candidates = read_vector<std::uint16_t>(geometry, 360 * 180 * dimensions[2]);
    const auto elevation = read_vector<double>(geometry, dimensions[0]);
    const auto azimuth = read_vector<double>(geometry, dimensions[0]);
    thx_interop::HrtfDirectionGrid grid(dimensions[2], candidates, elevation, azimuth);
    std::uint32_t queries{};
    read(geometry, queries);
    if (!queries) throw std::runtime_error("missing direction queries");
    for (std::uint32_t i = 0; i < queries; ++i) {
        std::array<double, 3> point{};
        std::int32_t expected{};
        read(geometry, point);
        read(geometry, expected);
        const auto selected = grid.select(point);
        if (!selected || expected < 0 || *selected != static_cast<std::size_t>(expected)) {
            throw std::runtime_error("direction mismatch at query " + std::to_string(i));
        }
    }
    require_end(geometry);
    std::cout << queries << " directions matched\n";

    ProbeTransform forward(true), inverse(false);
    std::vector<Spectrum> spectra(dimensions[0]);
    Error spectral_error;
    for (auto& spectrum : spectra) {
        std::array<float, 256> left{}, right{};
        Spectrum input{}, expected{};
        read(filters, left);
        read(filters, right);
        read(filters, expected);
        if (!thx_interop::pack_cached_hrtf_partition(left, right, 0, input) || !forward.execute(input, spectrum)) {
            throw std::runtime_error("could not prepare an HRTF spectrum");
        }
        spectral_error.add(spectrum, expected);
    }
    require_end(filters);
    spectral_error.report("prepared filter spectra");

    std::array<std::uint32_t, 2> header{};
    read(pcm, header);
    if (header[0] != frames || !header[1]) throw std::runtime_error("invalid direct source reference header");
    thx_interop::DirectHrtfSource source(frames, forward.executor(), inverse.executor());
    Error audio_error;
    for (std::uint32_t i = 0; i < header[1]; ++i) {
        std::array<double, 3> position{};
        double gain{};
        std::uint32_t fade{}, direction{};
        Block input{}, left{}, right{}, expected_left{}, expected_right{};
        read(pcm, position);
        read(pcm, gain);
        read(pcm, fade);
        read(pcm, direction);
        read(pcm, input);
        read(pcm, expected_left);
        read(pcm, expected_right);
        const auto selected = grid.select(position);
        if (!selected || *selected != direction ||
            !source.render(input, spectra[*selected], static_cast<float>(gain), fade, left, right)) {
            throw std::runtime_error("could not render original source probe block " + std::to_string(i));
        }
        audio_error.add(left, expected_left);
        audio_error.add(right, expected_right);
    }
    require_end(pcm);
    audio_error.report("direct source PCM");
    return spectral_error.peak <= spectrum_limit && audio_error.peak <= pcm_limit ? 0 : 2;
}

std::vector<char> load_asset(const char* path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto bytes = file.tellg();
    if (bytes <= 0) throw std::runtime_error("could not open nonempty VSImpl2019 asset");
    std::vector<char> data(static_cast<std::size_t>(bytes));
    file.seekg(0);
    if (!file.read(data.data(), bytes)) throw std::runtime_error("could not read VSImpl2019 asset");
    return data;
}

int render_cached(int argc, char** argv) {
    const auto directions = load_asset(argv[2]);
    const auto filters = load_asset(argv[3]);
    const auto room = load_asset(argv[4]);
    const thx_interop::ProfileAsset assets[]{
        {thx_interop::vsimpl_directions_asset, std::as_bytes(std::span(directions))},
        {thx_interop::vsimpl_filters_asset, std::as_bytes(std::span(filters))},
        {thx_interop::vsimpl_room_asset, std::as_bytes(std::span(room))}};
    const auto cicp = static_cast<std::uint32_t>(std::stoul(argv[5]));
    thx_interop::ProfileSource profile{{}, assets, {}, {}};
#ifdef __APPLE__
    thx_interop::AccelerateVsImpl2019 core(profile, cicp);
#else
    ProbeTransform forward(true), inverse(false);
    thx_interop::VsImpl2019Cached core(profile, cicp, forward.executor(), inverse.executor());
#endif
    std::ifstream file(argv[6], std::ios::binary);
    std::ofstream output(argv[7], std::ios::binary);
    if (!file || !output) return 1;

    const auto channels = core.format().input_channels;
    std::array<Block, 8> planar{};
    std::array<const float*, 8> planes{};
    for (std::size_t channel = 0; channel < channels; ++channel) planes[channel] = planar[channel].data();
    Block left{}, right{};
    std::vector<float> interleaved(frames * channels);
    const auto pose_block = argc == 13 ? std::stoul(argv[8]) : 0;
    std::size_t block_index = 0;
    while (file.read(reinterpret_cast<char*>(interleaved.data()), interleaved.size() * sizeof(float)) || file.gcount()) {
        const auto samples = static_cast<std::size_t>(file.gcount()) / sizeof(float);
        if (file.gcount() % (channels * sizeof(float))) return 1;
        const auto count = samples / channels;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            for (std::size_t i = 0; i < count; ++i) planar[channel][i] = interleaved[channels * i + channel];
            std::fill(planar[channel].begin() + count, planar[channel].end(), 0.0f);
        }
        if (argc == 13 && block_index == pose_block &&
            !core.set_head_rotation({std::stof(argv[9]), std::stof(argv[10]), std::stof(argv[11]), std::stof(argv[12])})) return 1;
        if (!core.process(std::span{planes}.first(channels), {left.data(), right.data()})) return 1;
        for (std::size_t i = 0; i < count; ++i) {
            interleaved[2 * i] = left[i];
            interleaved[2 * i + 1] = right[i];
        }
        output.write(reinterpret_cast<const char*>(interleaved.data()), count * 2 * sizeof(float));
        if (!output) return 1;
        ++block_index;
    }
    output.close();
    return file.bad() || !output ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 6) return compare(argv);
        if ((argc == 8 || argc == 13) && std::string_view(argv[1]) == "--render") return render_cached(argc, argv);
        std::cerr << "usage: hrtf_probe GEOMETRY FILTERS DIRECT_PCM SPECTRUM_TOLERANCE PCM_TOLERANCE\n"
                  << "       hrtf_probe --render GEOMETRY FILTERS ROOM CICP INPUT_RAW OUTPUT_RAW [BLOCK X Y Z W]\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
