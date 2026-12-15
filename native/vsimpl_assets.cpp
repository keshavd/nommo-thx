#include "vsimpl_assets.hpp"

#include "vsimpl.hpp"

#include <fstream>
#include <stdexcept>
#include <string>

namespace thx_interop {

VsImpl2019Assets::VsImpl2019Assets(const std::filesystem::path& directory, std::uint32_t cicp) {
    if (cicp != 2 && cicp != 6 && cicp != 12) {
        throw std::invalid_argument("unsupported cached VSImpl2019 input layout");
    }
    const std::array<std::string, 3> filenames{
        "directions.bin", "filters.bin", "room-" + std::to_string(cicp) + ".bin"};
    constexpr std::array names{vsimpl_directions_asset, vsimpl_filters_asset, vsimpl_room_asset};
    constexpr std::streamoff maximum_asset_bytes = 16 * 1024 * 1024;
    for (std::size_t index = 0; index < filenames.size(); ++index) {
        const auto path = directory / filenames[index];
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const auto length = static_cast<std::streamoff>(file.tellg());
        if (length <= 0 || length > maximum_asset_bytes) {
            throw std::runtime_error("missing or invalid THX asset " + path.string());
        }
        auto& bytes = data_[index];
        bytes.resize(static_cast<std::size_t>(length));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(bytes.data()), length)) {
            throw std::runtime_error("could not read THX asset " + path.string());
        }
        assets_[index] = {names[index], bytes};
    }
}

ProfileSource VsImpl2019Assets::profile() const noexcept {
    return {{}, assets_, {}, {}};
}

} // namespace thx_interop
