#include "spectrum.hpp"

#include <cstdint>
#include <cstdio>
#include <vector>

int main() {
    std::uint32_t bins{};
    if (std::fread(&bins, sizeof(bins), 1, stdin) != 1 || bins > 65536) return 1;
    std::vector<float> input(bins * 2), filter(bins * 2), accumulator(bins * 2);
    for (auto* buffer : {&input, &filter, &accumulator}) {
        if (std::fread(buffer->data(), sizeof(float), buffer->size(), stdin) != buffer->size()) return 1;
    }
    thx_interop::accumulate_conjugate_product(input, filter, accumulator);
    return std::fwrite(accumulator.data(), sizeof(float), accumulator.size(), stdout) == accumulator.size() ? 0 : 1;
}
