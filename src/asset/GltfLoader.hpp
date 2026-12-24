#pragma once

#include <memory>
#include <string>

#include "asset/ModelData.hpp"

namespace vkr {

// Loads a .gltf/.glb model with cgltf into immutable asset data. Node
// hierarchy is preserved as templates with local TRS; vertices stay in
// mesh-local space. Images keep views into mmap'd files where possible.
auto LoadModelData(const std::string &path) -> std::unique_ptr<ModelData>;

}  // namespace vkr
