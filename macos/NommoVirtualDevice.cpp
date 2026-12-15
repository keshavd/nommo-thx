#include "NommoDevices.hpp"

#include <aspl/Context.hpp>
#include <aspl/Device.hpp>
#include <aspl/Driver.hpp>
#include <aspl/Plugin.hpp>
#include <aspl/Tracer.hpp>

#include <cstddef>
#include <cstring>

namespace {

class VirtualDevice final : public aspl::Device {
public:
    VirtualDevice(const std::shared_ptr<aspl::Context>& context, const nommo::InputLayout& layout)
        : Device(context, parameters(layout)), layout_(layout) {
        aspl::StreamParameters stream;
        stream.Direction = aspl::Direction::Output;
        const auto stride = static_cast<UInt32>(sizeof(float) * layout.channels);
        stream.Format = {48000, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked,
                         stride, 1, stride, layout.channels, 32, 0};
        AddStreamAsync(stream);
    }

    std::vector<UInt8> GetPreferredChannelLayout() const override {
        AudioChannelLayout layout{};
        layout.mChannelLayoutTag = layout_.tag;
        std::vector<UInt8> bytes(offsetof(AudioChannelLayout, mChannelDescriptions));
        std::memcpy(bytes.data(), &layout, bytes.size());
        return bytes;
    }

    std::vector<AudioValueRange> GetAvailableSampleRates() const override {
        return {{48000, 48000}};
    }

private:
    static aspl::DeviceParameters parameters(const nommo::InputLayout& layout) {
        aspl::DeviceParameters result;
        result.Name = std::string("Nommo THX ") + layout.label;
        result.Manufacturer = "Nommo THX Project";
        result.DeviceUID = layout.device_uid;
        result.ModelUID = "io.github.keshavd.nommo-thx.virtual";
        result.ConfigurationApplicationBundleID = "io.github.keshavd.nommo-thx";
        result.SampleRate = 48000;
        result.ChannelCount = layout.channels;
        // One native processing block. Tap and USB transport add their own latency.
        result.Latency = 512;
        return result;
    }

    nommo::InputLayout layout_;
};

std::shared_ptr<aspl::Driver> create_driver() {
    auto tracer = std::make_shared<aspl::Tracer>(aspl::Tracer::Mode::Noop);
    auto context = std::make_shared<aspl::Context>(tracer);
    auto plugin = std::make_shared<aspl::Plugin>(context);
    for (const auto& layout : nommo::layouts) {
        plugin->AddDevice(std::make_shared<VirtualDevice>(context, layout));
    }
    return std::make_shared<aspl::Driver>(context, plugin);
}

} // namespace

extern "C" __attribute__((visibility("default"))) void* NommoVirtualDeviceFactory(CFAllocatorRef, CFUUIDRef type) {
    if (!type || !CFEqual(type, kAudioServerPlugInTypeUUID)) return nullptr;
    try {
        // The Core Audio process tap reads the device's mixed output from HAL.
        static const auto driver = create_driver();
        return driver->GetReference();
    } catch (...) {
        return nullptr;
    }
}
