#include "NommoRouting.hpp"

#include "vsimpl_accelerate.hpp"
#include "vsimpl_assets.hpp"

#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>
#import <Foundation/Foundation.h>
#include <IOKit/IOKitLib.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace nommo {

namespace {

void check(OSStatus status, const char* action) {
    if (status != noErr) throw std::runtime_error(std::string(action) + " returned " + std::to_string(status));
}

std::string cf_string(CFTypeRef value) {
    if (!value || CFGetTypeID(value) != CFStringGetTypeID()) return {};
    return [(__bridge NSString*)value UTF8String] ?: "";
}

std::vector<AudioObjectID> audio_devices() {
    const AudioObjectPropertyAddress address{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                              kAudioObjectPropertyElementMain};
    UInt32 bytes{};
    if (AudioObjectGetPropertyDataSize(system, &address, 0, nullptr, &bytes) != noErr) return {};
    std::vector<AudioObjectID> devices(bytes / sizeof(AudioObjectID));
    if (devices.empty() || AudioObjectGetPropertyData(system, &address, 0, nullptr, &bytes, devices.data()) != noErr) return {};
    devices.resize(bytes / sizeof(AudioObjectID));
    return devices;
}

bool is_stereo_output(AudioObjectID device) {
    const AudioObjectPropertyAddress address{kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeOutput,
                                              kAudioObjectPropertyElementMain};
    UInt32 bytes{};
    if (AudioObjectGetPropertyDataSize(device, &address, 0, nullptr, &bytes) != noErr || bytes < sizeof(UInt32)) {
        return false;
    }
    std::vector<std::max_align_t> storage((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto* buffers = reinterpret_cast<AudioBufferList*>(storage.data());
    if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &bytes, buffers) != noErr) return false;
    UInt32 channels = 0;
    for (UInt32 i = 0; i < buffers->mNumberBuffers; ++i) channels += buffers->mBuffers[i].mNumberChannels;
    return channels == 2;
}

bool equals_usb_id(io_registry_entry_t entry, CFStringRef key, int expected) {
    const auto value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
    if (!value) return false;
    int id = 0;
    const bool match = CFGetTypeID(value) == CFNumberGetTypeID() &&
        CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberIntType, &id) && id == expected;
    CFRelease(value);
    return match;
}

std::vector<std::string> nommo_usb_serials() {
    io_iterator_t devices{};
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &devices) != kIOReturnSuccess) {
        return {};
    }
    std::vector<std::string> serials;
    for (io_registry_entry_t entry; (entry = IOIteratorNext(devices)); IOObjectRelease(entry)) {
        if (!equals_usb_id(entry, CFSTR("idVendor"), usb_vendor) ||
            !equals_usb_id(entry, CFSTR("idProduct"), usb_product)) continue;
        const auto serial = IORegistryEntryCreateCFProperty(entry, CFSTR("USB Serial Number"), kCFAllocatorDefault, 0);
        serials.push_back(cf_string(serial));
        if (serial) CFRelease(serial);
    }
    IOObjectRelease(devices);
    return serials;
}

// HAL supplies Float32 PCM buffers in either one interleaved stream or separate planes.
struct PCMView {
    const AudioBufferList* list{};
    UInt32 channels{};
    UInt32 frames{};
    bool interleaved{};

    bool bind(const AudioBufferList* buffers, UInt32 count) noexcept {
        list = buffers;
        channels = count;
        if (!buffers || !buffers->mNumberBuffers) return true;
        interleaved = buffers->mNumberBuffers == 1;
        if (buffers->mNumberBuffers != (interleaved ? 1 : count)) return false;
        const auto per_buffer = interleaved ? count : 1;
        const auto stride = per_buffer * sizeof(float);
        frames = static_cast<UInt32>(buffers->mBuffers[0].mDataByteSize / stride);
        for (UInt32 i = 0; i < buffers->mNumberBuffers; ++i) {
            const auto& buffer = buffers->mBuffers[i];
            if (buffer.mNumberChannels != per_buffer || buffer.mDataByteSize != frames * stride ||
                (frames && !buffer.mData)) return false;
        }
        return true;
    }

    float* channel(UInt32 index) const noexcept {
        return static_cast<float*>(list->mBuffers[interleaved ? 0 : index].mData) + (interleaved ? index : 0);
    }
    UInt32 stride() const noexcept { return interleaved ? channels : 1; }
};

} // namespace

std::string device_uid(AudioObjectID device) {
    CFStringRef value{};
    if (!property(device, kAudioDevicePropertyDeviceUID, value)) return {};
    const auto uid = cf_string(value);
    if (value) CFRelease(value);
    return uid;
}

AudioObjectID find_device(const std::string& uid) {
    if (uid.empty()) return kAudioObjectUnknown;
    return device_for_uid((__bridge CFStringRef)[NSString stringWithUTF8String:uid.c_str()]);
}

AudioObjectID find_nommo_output() {
    const auto serials = nommo_usb_serials();
    if (serials.empty()) return kAudioObjectUnknown;
    AudioObjectID matched = kAudioObjectUnknown;
    for (const auto device : audio_devices()) {
        UInt32 transport{};
        if (!property(device, kAudioDevicePropertyTransportType, transport) ||
            transport != kAudioDeviceTransportTypeUSB || !is_stereo_output(device)) continue;
        const auto uid = device_uid(device);
        if (!uid.starts_with("AppleUSBAudioEngine:")) continue;
        const auto has_serial = std::ranges::any_of(serials, [&](const auto& serial) {
            return !serial.empty() && uid.find(":" + serial + ":") != std::string::npos;
        });
        // Devices with no serial descriptor use a location in Apple's UID.
        const auto has_product = uid.find(":Razer Nommo V2 X:") != std::string::npos ||
                                 uid.find(":Nommo V2 X:") != std::string::npos;
        if (!has_serial && !(serials.size() == 1 && has_product)) continue;
        if (matched != kAudioObjectUnknown) throw std::runtime_error("Multiple Nommo V2 X outputs are attached");
        matched = device;
    }
    return matched;
}

AudioObjectID find_builtin_output() {
    for (const auto device : audio_devices()) {
        UInt32 transport{};
        if (property(device, kAudioDevicePropertyTransportType, transport) &&
            transport == kAudioDeviceTransportTypeBuiltIn && is_stereo_output(device)) return device;
    }
    return kAudioObjectUnknown;
}

AudioObjectID default_output(AudioObjectPropertySelector selector) noexcept {
    AudioObjectID current{kAudioObjectUnknown};
    property(system, selector, current);
    return current;
}

void set_default_output(AudioObjectPropertySelector selector, AudioObjectID device) {
    const AudioObjectPropertyAddress address{selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    check(AudioObjectSetPropertyData(system, &address, 0, nullptr, sizeof(device), &device), "Set macOS output");
}

PlaybackRoute::PlaybackRoute(const InputLayout& layout, AudioObjectID speaker, const std::filesystem::path& assets)
    : channels_(layout.channels) {
    using namespace thx_interop;
    const VsImpl2019Assets local(assets, layout.cicp);
    renderer_ = std::make_unique<RenderBridge>(std::make_unique<AccelerateVsImpl2019>(local.profile(), layout.cicp));
    for (UInt32 i = 0; i < channels_; ++i) input_planes_[i] = input_[i].data();

    const auto speaker_uid = device_uid(speaker);
    if (speaker_uid.empty()) throw std::runtime_error("The Nommo USB output is unavailable");
    try {
        if (@available(macOS 14.2, *)) {
            const auto virtual_uid = [NSString stringWithUTF8String:layout.device_uid];
            CATapDescription* description = [[CATapDescription alloc] initExcludingProcesses:@[]
                                                                                andDeviceUID:virtual_uid withStream:0];
            description.privateTap = YES;
            description.name = @"Nommo THX Input";
            check(AudioHardwareCreateProcessTap(description, &tap_), "Create system audio tap");
            AudioStreamBasicDescription format{};
            if (!property(tap_, kAudioTapPropertyFormat, format) ||
                format.mSampleRate != VsImpl2019Cached::sample_rate || format.mChannelsPerFrame != channels_ ||
                format.mFormatID != kAudioFormatLinearPCM || !(format.mFormatFlags & kAudioFormatFlagIsFloat) ||
                format.mBitsPerChannel != 32) throw std::runtime_error("Core Audio did not provide the requested tap layout");

            CFStringRef tap_uid_ref{};
            if (!property(tap_, kAudioTapPropertyUID, tap_uid_ref) || !tap_uid_ref) {
                throw std::runtime_error("Core Audio did not publish the audio tap UID");
            }
            NSString* tap_uid = CFBridgingRelease(tap_uid_ref);
            NSString* uid = [NSString stringWithUTF8String:speaker_uid.c_str()];
            NSDictionary* specification = @{
                @kAudioAggregateDeviceNameKey: @"Nommo THX Playback",
                @kAudioAggregateDeviceUIDKey: NSUUID.UUID.UUIDString,
                @kAudioAggregateDeviceIsPrivateKey: @YES,
                @kAudioAggregateDeviceMainSubDeviceKey: uid,
                @kAudioAggregateDeviceSubDeviceListKey: @[@{@kAudioSubDeviceUIDKey: uid}],
                @kAudioAggregateDeviceTapListKey: @[@{@kAudioSubTapUIDKey: tap_uid,
                    @kAudioSubTapDriftCompensationKey: @YES}],
                @kAudioAggregateDeviceTapAutoStartKey: @NO,
            };
            check(AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)specification, &aggregate_),
                  "Create Nommo playback device");

            const AudioObjectPropertyAddress rate{kAudioDevicePropertyNominalSampleRate,
                kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
            const Float64 desired = VsImpl2019Cached::sample_rate;
            Float64 current{};
            if (!property(aggregate_, kAudioDevicePropertyNominalSampleRate, current) || current != desired) {
                check(AudioObjectSetPropertyData(aggregate_, &rate, 0, nullptr, sizeof(desired), &desired),
                      "Configure 48 kHz playback");
                if (!property(aggregate_, kAudioDevicePropertyNominalSampleRate, current) || current != desired) {
                    throw std::runtime_error("The playback device is still switching to 48 kHz");
                }
            }
            check(AudioDeviceCreateIOProcID(aggregate_, process, this, &io_), "Create the audio render callback");
            check(AudioDeviceStart(aggregate_, io_), "Start audio routing");
            running_ = true;
        } else {
            throw std::runtime_error("System-wide audio routing requires macOS 14.2 or newer");
        }
    } catch (...) {
        teardown();
        throw;
    }
}

PlaybackRoute::~PlaybackRoute() { teardown(); }

void PlaybackRoute::teardown() noexcept {
    if (running_) AudioDeviceStop(aggregate_, io_);
    if (io_) AudioDeviceDestroyIOProcID(aggregate_, io_);
    if (aggregate_ != kAudioObjectUnknown) AudioHardwareDestroyAggregateDevice(aggregate_);
    if (@available(macOS 14.2, *)) {
        if (tap_ != kAudioObjectUnknown) AudioHardwareDestroyProcessTap(tap_);
    }
}

OSStatus PlaybackRoute::process(AudioObjectID, const AudioTimeStamp*, const AudioBufferList* input,
                               const AudioTimeStamp*, AudioBufferList* output, const AudioTimeStamp*, void* context) noexcept {
    auto& route = *static_cast<PlaybackRoute*>(context);
    if (output && !route.render(input, *output)) {
        for (UInt32 i = 0; i < output->mNumberBuffers; ++i) {
            const auto& buffer = output->mBuffers[i];
            if (buffer.mData) std::memset(buffer.mData, 0, buffer.mDataByteSize);
        }
        route.render_failed_.store(true, std::memory_order_relaxed);
    }
    return noErr;
}

bool PlaybackRoute::render(const AudioBufferList* input, AudioBufferList& output) noexcept {
    PCMView source, destination;
    if (!source.bind(input, channels_) || !destination.bind(&output, 2)) return false;
    if (!destination.frames) return true;
    for (UInt32 offset = 0; offset < destination.frames;) {
        const auto count = std::min<UInt32>(destination.frames - offset, output_[0].size());
        const auto available = offset < source.frames ? std::min(count, source.frames - offset) : 0;
        for (UInt32 ch = 0; ch < channels_; ++ch) {
            if (available) {
                const auto* samples = source.channel(ch) + offset * source.stride();
                for (UInt32 i = 0; i < available; ++i) input_[ch][i] = samples[i * source.stride()];
            }
            std::fill(input_[ch].begin() + available, input_[ch].begin() + count, 0.0f);
        }
        if (!renderer_->render(count, std::span{input_planes_}.first(channels_), {output_[0].data(), output_[1].data()})) {
            return false;
        }
        for (UInt32 ch = 0; ch < 2; ++ch) {
            auto* samples = destination.channel(ch) + offset * destination.stride();
            for (UInt32 i = 0; i < count; ++i) samples[i * destination.stride()] = output_[ch][i];
        }
        offset += count;
    }
    return true;
}

} // namespace nommo
