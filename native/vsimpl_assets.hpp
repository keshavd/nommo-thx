#pragma once

#include "render_bridge.hpp"

#include <filesystem>

namespace thx_interop {

class VsImpl2019Assets {
public:
    VsImpl2019Assets(const std::filesystem::path& directory, std::uint32_t cicp);
    VsImpl2019Assets(const VsImpl2019Assets&) = delete;
    VsImpl2019Assets& operator=(const VsImpl2019Assets&) = delete;

    // Views remain valid for the lifetime of this object.
    ProfileSource profile() const noexcept;

private:
    std::array<std::vector<std::byte>, 3> data_;
    std::array<ProfileAsset, 3> assets_;
};

} // namespace thx_interop
