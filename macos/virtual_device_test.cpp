#include "NommoDevices.hpp"

#include <CoreFoundation/CoreFoundation.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace std::chrono_literals;

void check(OSStatus status, const char* operation) {
    if (status != kAudioHardwareNoError) {
        throw std::runtime_error(std::string(operation) + " returned " + std::to_string(status));
    }
}

AudioObjectID find_by_uid(const char* uid) {
    auto key = CFStringCreateWithCString(kCFAllocatorDefault, uid, kCFStringEncodingUTF8);
    if (!key) throw std::bad_alloc();
    AudioObjectID device = kAudioObjectUnknown;
    AudioValueTranslation translation{&key, sizeof(key), &device, sizeof(device)};
    const AudioObjectPropertyAddress address{kAudioHardwarePropertyTranslateUIDToDevice,
        kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 size = sizeof(translation);
    const auto result = AudioObjectGetPropertyData(nommo::system, &address, 0, nullptr, &size, &translation);
    CFRelease(key);
    check(result, "Translate device UID");
    return device;
}

struct Output {
    const UInt32 channels;
    std::atomic<unsigned> callbacks{};
    std::atomic<bool> invalid{};
};

OSStatus fill(AudioObjectID, const AudioTimeStamp*, const AudioBufferList*, const AudioTimeStamp*,
              AudioBufferList* output, const AudioTimeStamp*, void* context) {
    auto& state = *static_cast<Output*>(context);
    if (!output || !output->mNumberBuffers) return kAudioHardwareNoError;
    if (output->mNumberBuffers != 1 || output->mBuffers[0].mNumberChannels != state.channels) {
        state.invalid.store(true, std::memory_order_relaxed);
        return kAudioHardwareNoError;
    }
    auto& buffer = output->mBuffers[0];
    if (!buffer.mData || buffer.mDataByteSize == 0) return kAudioHardwareNoError;
    if (buffer.mDataByteSize % (sizeof(float) * state.channels) != 0) {
        state.invalid.store(true, std::memory_order_relaxed);
        return kAudioHardwareNoError;
    }
    const auto frames = buffer.mDataByteSize / (sizeof(float) * state.channels);
    auto* pcm = static_cast<float*>(buffer.mData);
    for (std::size_t frame = 0; frame < frames; ++frame) {
        for (UInt32 channel = 0; channel < state.channels; ++channel) {
            pcm[frame * state.channels + channel] = ((frame + channel) % 2 ? -.001f : .001f);
        }
    }
    state.callbacks.fetch_add(1, std::memory_order_relaxed);
    return kAudioHardwareNoError;
}

void verify_output(AudioObjectID device, const nommo::InputLayout& layout) {
    Float64 sample_rate{};
    UInt32 can_be_default{};
    AudioObjectID stream{};
    AudioChannelLayout channels{};
    UInt32 channel_size = sizeof(channels);
    const AudioObjectPropertyAddress layout_property{kAudioDevicePropertyPreferredChannelLayout,
        kAudioDevicePropertyScopeOutput, kAudioObjectPropertyElementMain};
    check(AudioObjectGetPropertyData(device, &layout_property, 0, nullptr, &channel_size, &channels),
          "Get output channel layout");
    if (channels.mChannelLayoutTag != layout.tag ||
        !nommo::property(device, kAudioDevicePropertyNominalSampleRate, sample_rate) || sample_rate != 48000.0 ||
        !nommo::property(device, kAudioDevicePropertyDeviceCanBeDefaultDevice, can_be_default,
                         kAudioDevicePropertyScopeOutput) || !can_be_default ||
        !nommo::property(device, kAudioDevicePropertyStreams, stream, kAudioDevicePropertyScopeOutput)) {
        throw std::runtime_error(std::string("Unexpected virtual endpoint properties for ") + layout.label);
    }
    AudioStreamBasicDescription format{};
    if (!nommo::property(stream, kAudioStreamPropertyVirtualFormat, format) ||
        format.mSampleRate != 48000.0 || format.mFormatID != kAudioFormatLinearPCM ||
        format.mFormatFlags != kAudioFormatFlagsNativeFloatPacked || format.mBitsPerChannel != 32 ||
        format.mChannelsPerFrame != layout.channels || format.mBytesPerFrame != layout.channels * sizeof(float)) {
        throw std::runtime_error(std::string("Unexpected stream format for ") + layout.label);
    }

    Output output{layout.channels};
    AudioDeviceIOProcID proc{};
    check(AudioDeviceCreateIOProcID(device, fill, &output, &proc), "Create virtual output client");
    const auto started = AudioDeviceStart(device, proc);
    if (started == kAudioHardwareNoError) {
        const auto deadline = std::chrono::steady_clock::now() + 4s;
        while (output.callbacks.load(std::memory_order_relaxed) < 3 &&
               !output.invalid.load(std::memory_order_relaxed) && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(20ms);
        }
    }
    const auto stopped = started == kAudioHardwareNoError ? AudioDeviceStop(device, proc) : started;
    const auto destroyed = AudioDeviceDestroyIOProcID(device, proc);
    check(started, "Start virtual output");
    check(stopped, "Stop virtual output");
    check(destroyed, "Dispose virtual output client");
    if (output.invalid.load() || output.callbacks.load() < 3) {
        throw std::runtime_error(std::string("Missing or invalid output callbacks for ") + layout.label);
    }
    std::printf("%s: %u channels at 48000 Hz, %u output callbacks\n",
                layout.label, static_cast<unsigned>(layout.channels), output.callbacks.load());
}

} // namespace

int main(int argc, char** argv) {
    try {
        const auto probe = argc == 2 && std::string_view(argv[1]) == "--probe";
        std::array<AudioObjectID, nommo::layouts.size()> devices{};
        const auto deadline = std::chrono::steady_clock::now() + (probe ? 1s : 15s);
        do {
            unsigned ready = 0;
            for (std::size_t index = 0; index < devices.size(); ++index) {
                devices[index] = find_by_uid(nommo::layouts[index].device_uid);
                ready += devices[index] != kAudioObjectUnknown;
            }
            if (ready == devices.size()) {
                if (!probe) {
                    for (std::size_t index = 0; index < devices.size(); ++index) {
                        verify_output(devices[index], nommo::layouts[index]);
                    }
                }
                return 0;
            }
            std::this_thread::sleep_for(100ms);
        } while (std::chrono::steady_clock::now() < deadline);
        throw std::runtime_error("Core Audio did not publish all three installed virtual device UIDs");
    } catch (const std::exception& issue) {
        std::fprintf(stderr, "%s\n", issue.what());
        return 1;
    }
}
