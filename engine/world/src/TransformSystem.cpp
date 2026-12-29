#include "world/TransformSystem.hpp"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vkr {

void TransformSystem::Propagate(World &world) const {
  entt::registry &registry = world.Registry();
  std::vector<std::pair<int, entt::entity>> dirty;
  for (const entt::entity entity : registry.view<DirtyTransform, LocalTransform>()) {
    int depth = 0;
    entt::entity current = entity;
    while (registry.valid(current)) {
      const Parent *parent = registry.try_get<Parent>(current);
      if (parent == nullptr || !registry.valid(parent->value)) {
        break;
      }
      current = parent->value;
      ++depth;
    }
    dirty.emplace_back(depth, entity);
  }
  std::stable_sort(dirty.begin(), dirty.end(),
                   [](const auto &a, const auto &b) { return a.first < b.first; });
  for (const auto &[depth, entity] : dirty) {
    static_cast<void>(depth);
    if (!registry.valid(entity)) {
      continue;
    }
    const LocalTransform *local = registry.try_get<LocalTransform>(entity);
    if (local == nullptr) {
      registry.remove<DirtyTransform>(entity);
      continue;
    }
    glm::mat4 parent_world(1.0F);
    if (const Parent *parent = registry.try_get<Parent>(entity);
        parent != nullptr && registry.valid(parent->value)) {
      if (const WorldTransform *parent_transform =
              registry.try_get<WorldTransform>(parent->value);
          parent_transform != nullptr) {
        parent_world = parent_transform->current;
      }
    }
    const glm::mat4 world_matrix = parent_world * local->Matrix();
    if (WorldTransform *transform = registry.try_get<WorldTransform>(entity);
        transform != nullptr) {
      transform->current = world_matrix;
    } else {
      registry.emplace<WorldTransform>(entity, WorldTransform{.current = world_matrix});
    }
    registry.remove<DirtyTransform>(entity);
  }
}

}  // namespace vkr
