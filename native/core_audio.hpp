#pragma once

#include "render_bridge.hpp"

#include <AudioToolbox/AudioUnit.h>

namespace thx_interop {

// The AU host owns the pull buffer and allocates it before rendering. Supply
// mono buffers for each channel in noninterleaved native float32 format.
class CoreAudioRenderBridge {
public:
    explicit CoreAudioRenderBridge(std::unique_ptr<SpatialCore> engine);
    BlockFormat format() const noexcept { return bridge_.format(); }
    double latency_seconds() const noexcept;
    void reset() noexcept { bridge_.reset(); }

    OSStatus render(UInt32 frames, const AudioBufferList& input, AudioBufferList& output) noexcept;

private:
    RenderBridge bridge_;
    std::vector<const float*> input_views_;
};

} // namespace thx_interop
