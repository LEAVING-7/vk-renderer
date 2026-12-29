#pragma once

#include <string>

#include "asset/AssetRegistry.hpp"
#include "world/World.hpp"

namespace vkr {

// Versioned JSON scene format (.vkrscene), serialized through Glaze:
//   { "version": 3, "prefabs": [...], "directional_lights": [...],
//     "point_lights": [...], "spot_lights": [...] }
// Unknown keys are ignored and missing fields use defaults so older/newer
// files remain loadable. The legacy v1/v2 line-based text format is still
// accepted on load.
auto SaveWorldScene(const World &world, const AssetRegistry &assets, const std::string &path)
    -> bool;

auto LoadWorldScene(World &world, AssetRegistry &assets, const std::string &path) -> bool;

}  // namespace vkr
