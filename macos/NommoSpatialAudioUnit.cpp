#include "core_audio.hpp"
#include "vsimpl_accelerate.hpp"
#include "vsimpl_assets.hpp"

#include <AudioUnitSDK/AUBase.h>
#include <AudioUnitSDK/AUPlugInDispatch.h>
#include <os/log.h>

#include <cstddef>
#include <cstdlib>

namespace {

using thx_interop::AccelerateVsImpl2019;
using thx_interop::CoreAudioRenderBridge;
using thx_interop::VsImpl2019Assets;
using thx_interop::VsImpl2019Cached;

struct Layout {
    UInt32 channels;
    UInt32 cicp;
    AudioChannelLayoutTag tag;
};

constexpr Layout layouts[]{
    {2, 2, kAudioChannelLayoutTag_Stereo},
    {6, 6, kAudioChannelLayoutTag_AudioUnit_5_1},
    {8, 12, kAudioChannelLayoutTag_AudioUnit_7_1},
};

const Layout* layout_for(UInt32 channels) noexcept {
    for (const auto& layout : layouts) {
        if (layout.channels == channels) return &layout;
    }
    return nullptr;
}

constexpr auto stream_flags = static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeFloatPacked) |
                              kAudioFormatFlagIsNonInterleaved;
constexpr AudioStreamBasicDescription stereo_format{
    VsImpl2019Cached::sample_rate, kAudioFormatLinearPCM, stream_flags,
    sizeof(float), 1, sizeof(float), 2, 8 * sizeof(float), 0
};

class NommoSpatialAudioUnit final : public ausdk::AUBase {
public:
    explicit NommoSpatialAudioUnit(AudioComponentInstance instance) : AUBase(instance, 1, 1) {
        CreateElements();
        Input(0).SetStreamFormat(stereo_format);
        Output(0).SetStreamFormat(stereo_format);
    }

    bool StreamFormatWritable(AudioUnitScope, AudioUnitElement) override { return !IsInitialized(); }
    bool CanScheduleParameters() const noexcept AUSDK_RTSAFE override { return false; }

    bool ValidFormat(AudioUnitScope scope, AudioUnitElement bus,
                     const AudioStreamBasicDescription& format) override {
        return bus == 0 && format.mSampleRate == VsImpl2019Cached::sample_rate &&
               format.mFormatFlags == stream_flags && AUBase::ValidFormat(scope, bus, format) &&
               (scope == kAudioUnitScope_Input ? layout_for(format.mChannelsPerFrame) != nullptr
                                               : format.mChannelsPerFrame == 2);
    }

    UInt32 SupportedNumChannels(const AUChannelInfo** channels) override {
        static constexpr AUChannelInfo supported[]{{2, 2}, {6, 2}, {8, 2}};
        if (channels) *channels = supported;
        return std::size(supported);
    }

    OSStatus Initialize() override {
        const auto input = GetStreamFormat(kAudioUnitScope_Input, 0);
        const auto output = GetStreamFormat(kAudioUnitScope_Output, 0);
        if (!ValidFormat(kAudioUnitScope_Input, 0, input) || !ValidFormat(kAudioUnitScope_Output, 0, output)) {
            return kAudioUnitErr_FormatNotSupported;
        }

        try {
            const char* home = std::getenv("HOME");
            if (!home || !*home) return kAudioUnitErr_FailedInitialization;
            const auto directory = std::filesystem::path(home) / "Library/Application Support/Nommo THX";
            const VsImpl2019Assets assets(directory, layout_for(input.mChannelsPerFrame)->cicp);
            auto core = std::make_unique<AccelerateVsImpl2019>(assets.profile(), layout_for(input.mChannelsPerFrame)->cicp);
            const auto tail = static_cast<double>(core->maximum_tail_frames()) / core->format().sample_rate;
            bridge_ = std::make_unique<CoreAudioRenderBridge>(std::move(core));
            tail_seconds_ = tail;
            return noErr;
        } catch (const std::exception& error) {
            os_log_error(OS_LOG_DEFAULT, "Nommo THX initialization failed: %{public}s", error.what());
            return kAudioUnitErr_FailedInitialization;
        }
    }

    void Cleanup() override { bridge_.reset(); }

    OSStatus Reset(AudioUnitScope scope, AudioUnitElement bus) override {
        if (bridge_) bridge_->reset();
        return AUBase::Reset(scope, bus);
    }

    Float64 GetLatency() AUSDK_RTSAFE override {
        return static_cast<double>(VsImpl2019Cached::block_frames) / VsImpl2019Cached::sample_rate;
    }
    Float64 GetTailTime() AUSDK_RTSAFE override { return tail_seconds_; }
    bool SupportsTail() AUSDK_RTSAFE override { return true; }

    OSStatus Render(AudioUnitRenderActionFlags& flags, const AudioTimeStamp& time, UInt32 frames) AUSDK_RTSAFE override {
        const auto result = PullInput(0, flags, time, frames);
        if (result != noErr) return result;
        // Earlier blocks can produce a room tail even when this input slice is silent.
        flags &= ~kAudioUnitRenderAction_OutputIsSilence;
        return bridge_->render(frames, Input(0).GetBufferList(), Output(0).GetBufferList());
    }

protected:
    std::vector<AudioChannelLayoutTag> GetChannelLayoutTags(AudioUnitScope scope, AudioUnitElement) override {
        if (scope == kAudioUnitScope_Input) return {layouts[0].tag, layouts[1].tag, layouts[2].tag};
        return {layouts[0].tag};
    }

    UInt32 GetAudioChannelLayout(AudioUnitScope scope, AudioUnitElement bus,
                                 AudioChannelLayout* value, bool& writable) override {
        const auto* layout = layout_for(GetStreamFormat(scope, bus).mChannelsPerFrame);
        if (!layout) return 0;
        writable = !IsInitialized();
        if (value) {
            value->mChannelLayoutTag = layout->tag;
            value->mChannelBitmap = 0;
            value->mNumberChannelDescriptions = 0;
        }
        return offsetof(AudioChannelLayout, mChannelDescriptions);
    }

    OSStatus SetAudioChannelLayout(AudioUnitScope scope, AudioUnitElement bus,
                                   const AudioChannelLayout* value) override {
        const auto* layout = layout_for(GetStreamFormat(scope, bus).mChannelsPerFrame);
        if (!value || !layout || value->mChannelLayoutTag != layout->tag) return kAudioUnitErr_InvalidPropertyValue;
        return noErr;
    }

private:
    std::unique_ptr<CoreAudioRenderBridge> bridge_;
    double tail_seconds_{};
};

} // namespace

AUSDK_COMPONENT_ENTRY(ausdk::AUBaseFactory, NommoSpatialAudioUnit)
