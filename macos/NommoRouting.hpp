#pragma once

#include "NommoDevices.hpp"
#include "render_bridge.hpp"

#include <atomic>
#include <filesystem>
#include <string>

namespace nommo {

std::string device_uid(AudioObjectID device);
AudioObjectID find_device(const std::string& uid);
AudioObjectID find_nommo_output();
AudioObjectID find_builtin_output();
AudioObjectID default_output(AudioObjectPropertySelector selector) noexcept;
void set_default_output(AudioObjectPropertySelector selector, AudioObjectID device);

class PlaybackRoute {
public:
    PlaybackRoute(const InputLayout& layout, AudioObjectID speaker, const std::filesystem::path& assets);
    ~PlaybackRoute();
    PlaybackRoute(const PlaybackRoute&) = delete;
    PlaybackRoute& operator=(const PlaybackRoute&) = delete;

    bool healthy() const noexcept { return !render_failed_.load(std::memory_order_relaxed); }

private:
    static OSStatus process(AudioObjectID device, const AudioTimeStamp* now, const AudioBufferList* input,
                            const AudioTimeStamp* input_time, AudioBufferList* output,
                            const AudioTimeStamp* output_time, void* context) noexcept;
    void teardown() noexcept;
    bool render(const AudioBufferList* input, AudioBufferList& output) noexcept;

    const UInt32 channels_;
    std::unique_ptr<thx_interop::RenderBridge> renderer_;
    AudioObjectID tap_{kAudioObjectUnknown};
    AudioObjectID aggregate_{kAudioObjectUnknown};
    AudioDeviceIOProcID io_{};
    bool running_{};
    std::atomic<bool> render_failed_{};
    std::array<std::array<float, 512>, 8> input_{};
    std::array<std::array<float, 512>, 2> output_{};
    std::array<const float*, 8> input_planes_{};
};

} // namespace nommo
