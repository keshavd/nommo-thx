#include "render_bridge.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace thx_interop {

RenderBridge::RenderBridge(std::unique_ptr<SpatialCore> core) : core_(std::move(core)) {
    if (!core_) {
        throw std::invalid_argument("an initialized THX core is required");
    }
    format_ = core_->format();
    if ((format_.sample_rate != 44100 && format_.sample_rate != 48000) || !format_.frames ||
        !format_.input_channels || format_.frames > input_block_.max_size() / format_.input_channels) {
        throw std::invalid_argument("invalid THX block format");
    }
    input_block_.resize(format_.frames * format_.input_channels);
    for (std::size_t channel = 0; channel < format_.input_channels; ++channel) {
        input_planes_.push_back(input_block_.data() + channel * format_.frames);
    }
    for (auto& channel : output_block_) {
        channel.resize(format_.frames);
    }
}

void RenderBridge::reset() noexcept {
    core_->reset();
    cursor_ = 0;
    failed_ = false;
    for (auto& channel : output_block_) {
        std::fill(channel.begin(), channel.end(), 0.0f);
    }
}

bool RenderBridge::render(std::size_t frames, std::span<const float* const> input, Stereo output) noexcept {
    if (input.size() != format_.input_channels ||
        (frames && (!output[0] || !output[1] || std::ranges::find(input, nullptr) != input.end()))) {
        return false;
    }
    for (std::size_t consumed = 0; consumed < frames && !failed_;) {
        const auto count = std::min(frames - consumed, format_.frames - cursor_);
        for (std::size_t channel = 0; channel < input.size(); ++channel) {
            std::copy_n(input[channel] + consumed, count,
                        input_block_.data() + channel * format_.frames + cursor_);
        }
        for (std::size_t channel = 0; channel < output.size(); ++channel) {
            std::copy_n(output_block_[channel].data() + cursor_, count, output[channel] + consumed);
        }
        cursor_ += count;
        consumed += count;
        if (cursor_ == format_.frames) {
            failed_ = !core_->process(input_planes_, {output_block_[0].data(), output_block_[1].data()});
            cursor_ = 0;
        }
    }
    if (failed_ && frames) {
        for (auto* channel : output) {
            std::fill_n(channel, frames, 0.0f);
        }
    }
    return !failed_;
}

} // namespace thx_interop
