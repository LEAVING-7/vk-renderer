#pragma once

#include <string>

#include "asset/AssetRegistry.hpp"
#include "world/World.hpp"

namespace vkr {

// Versioned JSON scene format (.vkrscene), serialized through Glaze and
// described by schemas/vkrscene.schema.json. Unknown keys, missing fields,
// unsupported versions and schema constraint violations are rejected; a failed
// load leaves the world untouched.
auto SaveWorldScene(const World &world, const AssetRegistry &assets, const std::string &path)
    -> bool;

auto LoadWorldScene(World &world, AssetRegistry &assets, const std::string &path) -> bool;

}  // namespace vkr
