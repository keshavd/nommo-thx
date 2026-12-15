#include "core_audio.hpp"
#include "vsimpl_accelerate.hpp"
#include "vsimpl_assets.hpp"

#include <CoreFoundation/CoreFoundation.h>

#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace {

constexpr UInt32 total = 1536;

void check(OSStatus status, const char* operation) {
    if (status != noErr) throw std::runtime_error(std::string(operation) + " returned " + std::to_string(status));
}

struct Input {
    std::array<std::array<float, total>, 8> samples{};
    UInt32 channels{};
};

OSStatus pull(void* context, AudioUnitRenderActionFlags*, const AudioTimeStamp* time,
              UInt32, UInt32 frames, AudioBufferList* output) {
    auto& input = *static_cast<Input*>(context);
    const auto start = static_cast<UInt32>(time->mSampleTime);
    if (output->mNumberBuffers != input.channels || start + frames > total) return kAudioUnitErr_InvalidParameter;
    for (std::size_t i = 0; i < input.channels; ++i) {
        output->mBuffers[i] = AudioBuffer{1, static_cast<UInt32>(frames * sizeof(float)), input.samples[i].data() + start};
    }
    return noErr;
}

void run(AudioUnit unit, UInt32 channels, UInt32 cicp) {
    const AudioStreamBasicDescription input_format{48000, kAudioFormatLinearPCM,
        static_cast<AudioFormatFlags>(kAudioFormatFlagsNativeFloatPacked) | kAudioFormatFlagIsNonInterleaved,
        sizeof(float), 1, sizeof(float), channels, 8 * sizeof(float), 0};
    check(AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0,
                               &input_format, sizeof(input_format)), "set input format");
    auto wrong_format = input_format;
    wrong_format.mSampleRate = 44100;
    if (AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0,
            &wrong_format, sizeof(wrong_format)) != kAudioUnitErr_FormatNotSupported) {
        throw std::runtime_error("unsupported sample rate was accepted");
    }

    Input input;
    input.channels = channels;
    std::array<float, total> impulse_left{}, impulse_right{};
    for (UInt32 i = 0; i < channels; ++i) {
        const auto offset = 29 + 11 * i;
        const auto level = static_cast<float>(i + 1) / 32;
        const auto gain = static_cast<float>(i + 1) / 8;
        input.samples[i][offset] = level;
        const auto result = offset + 512 + 1;
        impulse_left[result] = level * gain * .5f;
        impulse_right[result] = level * gain * -.25f;
    }
    const AURenderCallbackStruct callback{pull, &input};
    check(AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0,
                               &callback, sizeof(callback)), "set input callback");
    check(AudioUnitInitialize(unit), "initialize");
    Float64 latency{};
    UInt32 length = sizeof(latency);
    check(AudioUnitGetProperty(unit, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0,
                               &latency, &length), "get latency");
    if (latency != 512.0 / 48000) throw std::runtime_error("incorrect Audio Unit latency");

    const auto path = std::filesystem::path(std::getenv("HOME")) / "Library/Application Support/Nommo THX";
    const thx_interop::VsImpl2019Assets assets(path, cicp);
    thx_interop::RenderBridge expected(std::make_unique<thx_interop::AccelerateVsImpl2019>(assets.profile(), cicp));
    std::array<const float*, 8> planes{};
    for (UInt32 i = 0; i < channels; ++i) planes[i] = input.samples[i].data();
    std::array<float, total> left{}, right{}, expected_left{}, expected_right{};
    if (!expected.render(total, std::span{planes}.first(channels), {expected_left.data(), expected_right.data()})) {
        throw std::runtime_error("direct renderer failed");
    }
    AudioTimeStamp timestamp{};
    timestamp.mFlags = kAudioTimeStampSampleTimeValid;
    UInt32 offset = 0;
    struct StereoBuffers {
        UInt32 count;
        AudioBuffer planes[2];
    };
    static_assert(offsetof(StereoBuffers, planes) == offsetof(AudioBufferList, mBuffers));
    for (UInt32 frames : {127, 385, 433, 591}) {
        AudioUnitRenderActionFlags flags = 0;
        timestamp.mSampleTime = offset;
        const auto bytes = static_cast<UInt32>(frames * sizeof(float));
        StereoBuffers buffers{2, {{1, bytes, left.data() + offset}, {1, bytes, right.data() + offset}}};
        check(AudioUnitRender(unit, &flags, &timestamp, 0, frames, reinterpret_cast<AudioBufferList*>(&buffers)),
              "render");
        offset += frames;
    }

    constexpr float tolerance = 1e-7f;
    for (UInt32 i = 0; i < total; ++i) {
        if (!(std::abs(left[i] - expected_left[i]) <= tolerance && std::abs(right[i] - expected_right[i]) <= tolerance)) {
            std::fprintf(stderr, "CICP %u at %u: got %.9g %.9g, expected %.9g %.9g\n",
                         cicp, i, left[i], right[i], expected_left[i], expected_right[i]);
            throw std::runtime_error("Audio Unit output differs from direct rendering at frame " + std::to_string(i));
        }
        if (!(std::abs(left[i] - impulse_left[i]) <= tolerance && std::abs(right[i] - impulse_right[i]) <= tolerance)) {
            std::fprintf(stderr, "CICP %u at %u: got %.9g %.9g, impulse target %.9g %.9g\n",
                         cicp, i, left[i], right[i], impulse_left[i], impulse_right[i]);
            throw std::runtime_error("Audio Unit impulse response differs at frame " + std::to_string(i));
        }
    }
    check(AudioUnitReset(unit, kAudioUnitScope_Global, 0), "reset");
    check(AudioUnitUninitialize(unit), "uninitialize");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    try {
        const auto url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8*>(argv[1]),
                                                                 std::char_traits<char>::length(argv[1]), true);
        const auto bundle = url ? CFBundleCreate(nullptr, url) : nullptr;
        if (url) CFRelease(url);
        if (!bundle) throw std::runtime_error("could not locate the Audio Unit bundle");
        const auto factory = reinterpret_cast<AudioComponentFactoryFunction>(
            CFBundleGetFunctionPointerForName(bundle, CFSTR("NommoSpatialAudioUnitFactory")));
        if (!factory) throw std::runtime_error("could not load the Audio Unit factory");
        constexpr AudioComponentDescription description{kAudioUnitType_Effect, 0x4e6d5448, 0x4b736876, 0, 0};
        const auto component = AudioComponentRegister(&description, CFSTR("Nommo THX Project: Spatial Audio"), 256, factory);
        if (!component) throw std::runtime_error("could not register the Audio Unit");
        AudioUnit unit{};
        check(AudioComponentInstanceNew(component, &unit), "instantiate");
        run(unit, 2, 2);
        run(unit, 6, 6);
        run(unit, 8, 12);
        check(AudioComponentInstanceDispose(unit), "dispose");
        CFRelease(bundle);
        std::puts("Audio Unit render matched direct Accelerate output for stereo, 5.1, and 7.1");
        return 0;
    } catch (const std::exception& problem) {
        std::fprintf(stderr, "%s\n", problem.what());
        return 1;
    }
}
