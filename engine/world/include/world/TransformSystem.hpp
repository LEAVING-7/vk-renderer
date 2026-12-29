#pragma once

#include "world/World.hpp"

namespace vkr {

// Recomputes world matrices for dirty subtrees, processing parents before
// children (depth-sorted). Only entities tagged DirtyTransform are visited.
class TransformSystem final {
 public:
  void Propagate(World &world) const;
};

}  // namespace vkr
