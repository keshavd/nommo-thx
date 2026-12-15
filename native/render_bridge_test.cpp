#include "render_bridge.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>

using namespace thx_interop;

namespace {

void require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

class TestBlockProbe final : public SpatialCore {
public:
    BlockFormat format() const noexcept override { return {48000, 4, 2}; }
    void reset() noexcept override { calls = 0; }
    bool process(std::span<const float* const> input, Stereo output) noexcept override {
        ++calls;
        if (fail) {
            return false;
        }
        std::copy_n(input[1], 4, output[0]);
        std::copy_n(input[0], 4, output[1]);
        return true;
    }
    int calls{};
    bool fail{};
};

} // namespace

int main() {
    auto core = std::make_unique<TestBlockProbe>();
    auto* probe = core.get();
    RenderBridge bridge(std::move(core));
    std::array<float, 12> left_input{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    std::array<float, 12> right_input{-1, -2, -3, -4, -5, -6, -7, -8, -9, -10, -11, -12};
    std::array<float, 12> left_output{}, right_output{};
    auto render = [&](std::size_t start, std::size_t length) {
        const std::array input{static_cast<const float*>(left_input.data() + start),
                               static_cast<const float*>(right_input.data() + start)};
        return bridge.render(length, input, {left_output.data() + start, right_output.data() + start});
    };

    require(bridge.latency_frames() == 4);
    require(render(0, 3) && probe->calls == 0);
    require(render(3, 6) && probe->calls == 2);
    require(render(9, 3) && probe->calls == 3);
    for (std::size_t frame = 0; frame < 12; ++frame) {
        require(left_output[frame] == (frame < 4 ? 0 : right_input[frame - 4]));
        require(right_output[frame] == (frame < 4 ? 0 : left_input[frame - 4]));
    }

    probe->fail = true;
    require(!render(0, 5) && probe->calls == 4);
    require(!render(5, 7) && probe->calls == 4);
    require(std::ranges::all_of(left_output, [](float value) { return value == 0; }));
    require(std::ranges::all_of(right_output, [](float value) { return value == 0; }));
    probe->fail = false;
    bridge.reset();
    require(render(0, 6) && probe->calls == 1);
    require(left_output[3] == 0 && left_output[4] == -1);
    require(right_output[3] == 0 && right_output[4] == 1);
}
