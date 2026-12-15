#include "core_audio.hpp"

#include <utility>

namespace thx_interop {

namespace {

bool valid_plane(const AudioBuffer& buffer, UInt32 frames) noexcept {
    return buffer.mNumberChannels == 1 && frames <= buffer.mDataByteSize / sizeof(float) &&
           (buffer.mData || frames == 0);
}

} // namespace

CoreAudioRenderBridge::CoreAudioRenderBridge(std::unique_ptr<SpatialCore> engine)
    : bridge_(std::move(engine)), input_views_(bridge_.format().input_channels) {}

double CoreAudioRenderBridge::latency_seconds() const noexcept {
    return static_cast<double>(bridge_.latency_frames()) / format().sample_rate;
}

OSStatus CoreAudioRenderBridge::render(UInt32 frames, const AudioBufferList& input,
                                      AudioBufferList& output) noexcept {
    Stereo output_views{};
    if (input.mNumberBuffers != input_views_.size() || output.mNumberBuffers != output_views.size()) {
        return kAudioUnitErr_FormatNotSupported;
    }
    for (std::size_t channel = 0; channel < input_views_.size(); ++channel) {
        const auto& buffer = input.mBuffers[channel];
        if (!valid_plane(buffer, frames)) {
            return kAudioUnitErr_InvalidParameter;
        }
        input_views_[channel] = static_cast<const float*>(buffer.mData);
    }
    for (std::size_t channel = 0; channel < output_views.size(); ++channel) {
        const auto& buffer = output.mBuffers[channel];
        if (!valid_plane(buffer, frames)) {
            return kAudioUnitErr_InvalidParameter;
        }
        output_views[channel] = static_cast<float*>(buffer.mData);
    }
    return bridge_.render(frames, input_views_, output_views) ? noErr : kAudioUnitErr_CannotDoInCurrentContext;
}

} // namespace thx_interop
