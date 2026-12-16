#pragma once

#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>

#include <array>
#include <cstdint>

namespace nommo {

inline constexpr std::uint16_t usb_vendor = 0x1532;
inline constexpr std::uint16_t usb_product = 0x055e;
inline constexpr AudioObjectID system = kAudioObjectSystemObject;

struct InputLayout {
    UInt32 channels;
    std::uint32_t cicp;
    AudioChannelLayoutTag tag;
    const char* label;
    const char* device_uid;
};

inline constexpr std::array layouts{
    InputLayout{2, 2, kAudioChannelLayoutTag_Stereo, "Stereo", "io.github.keshavd.nommo-thx.stereo"},
    InputLayout{6, 6, kAudioChannelLayoutTag_AudioUnit_5_1, "5.1", "io.github.keshavd.nommo-thx.5-1"},
    InputLayout{8, 12, kAudioChannelLayoutTag_AudioUnit_7_1, "7.1", "io.github.keshavd.nommo-thx.7-1"}
};

inline AudioObjectID device_for_uid(CFStringRef uid) noexcept {
    AudioObjectID device = kAudioObjectUnknown;
    if (!uid) return device;
    const AudioObjectPropertyAddress address{kAudioHardwarePropertyTranslateUIDToDevice,
        kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 size = sizeof(device);
    if (AudioObjectGetPropertyData(system, &address, sizeof(uid), &uid, &size, &device) != kAudioHardwareNoError ||
        size != sizeof(device)) return kAudioObjectUnknown;
    return device;
}

template <typename T>
bool property(AudioObjectID object, AudioObjectPropertySelector selector, T& value,
              AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) noexcept {
    const AudioObjectPropertyAddress address{selector, scope, kAudioObjectPropertyElementMain};
    UInt32 size = sizeof(value);
    return AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value) == kAudioHardwareNoError &&
           size == sizeof(value);
}

} // namespace nommo
