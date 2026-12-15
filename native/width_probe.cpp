#include "speaker_profile.hpp"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

int main(int argc, char** argv) {
    if (argc != 6) return 1;
    const auto block = std::strtoul(argv[4], nullptr, 10);
    if (!block || block > 16384) return 1;
    const auto mode = std::strtoul(argv[5], nullptr, 10);
    if (mode < 13 || mode > 15) return 1;
    std::ifstream settings(argv[1], std::ios::binary);
    if (!settings) return 1;
    std::vector<char> blob(std::istreambuf_iterator<char>{settings}, std::istreambuf_iterator<char>{});
    const std::array assets{thx_interop::ProfileAsset{thx_interop::speaker_tuning_asset,
                                                    std::as_bytes(std::span{blob})}};
    std::unique_ptr<thx_interop::SpatialCore> core;
    try {
        core = thx_interop::open_speaker_core({{}, assets, {}, {}}, 48000, 2, mode, block);
    } catch (const std::invalid_argument&) {
        return 1;
    }
    std::ifstream input(argv[2], std::ios::binary);
    std::ofstream output(argv[3], std::ios::binary | std::ios::trunc);
    if (!input || !output) return 1;

    std::vector<std::array<float, 2>> interleaved(block);
    std::vector<float> left(block), right(block), left_out(block), right_out(block);
    const std::array<const float*, 2> planes{left.data(), right.data()};
    for (;;) {
        input.read(reinterpret_cast<char*>(interleaved.data()), sizeof(interleaved[0]) * block);
        const auto count = static_cast<std::size_t>(input.gcount());
        if (!count) break;
        if (count % sizeof(interleaved[0])) return 1;
        const auto frames = count / sizeof(interleaved[0]);
        for (std::size_t i = 0; i < block; ++i) {
            left[i] = i < frames ? interleaved[i][0] : 0.0f;
            right[i] = i < frames ? interleaved[i][1] : 0.0f;
        }
        if (!core->process(planes, {left_out.data(), right_out.data()})) return 1;
        for (std::size_t i = 0; i < frames; ++i) {
            interleaved[i] = {left_out[i], right_out[i]};
        }
        output.write(reinterpret_cast<const char*>(interleaved.data()), count);
    }
    output.close();
    return input.bad() || !output;
}
