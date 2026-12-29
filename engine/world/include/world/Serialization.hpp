#pragma once

#include <string>

#include "asset/AssetRegistry.hpp"
#include "world/World.hpp"

namespace vkr {

// Minimal versioned text scene/prefab format (development format; a cooked
// binary format can replace it later without changing the runtime API).
// Lines:
//   vkrscene <version>
//   prefab "<path>" tx ty tz qx qy qz qw sx sy sz
//   directional_light "<name>" azimuth elevation intensity active
// Unknown records are ignored and missing fields use defaults so older/newer
// files remain loadable.
auto SaveWorldScene(const World &world, const AssetRegistry &assets, const std::string &path)
    -> bool;

auto LoadWorldScene(World &world, AssetRegistry &assets, const std::string &path) -> bool;

}  // namespace vkr
