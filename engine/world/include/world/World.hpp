#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "asset/AssetId.hpp"
#include "world/Components.hpp"

#include <entt/entt.hpp>

#include <glm/glm.hpp>

namespace vkr {

class AssetRegistry;

// EnTT-backed runtime world. Entities freely compose transform hierarchy,
// render, camera and light components; systems are plain functions ordered by
// the runtime (TransformSystem, AnimationSystem, RenderSync).
class World final {
 public:
  World() = default;
  World(const World &) = delete;
  auto operator=(const World &) -> World & = delete;
  ~World() = default;

  [[nodiscard]]
  auto Registry() -> entt::registry & {
    return registry_;
  }

  [[nodiscard]]
  auto Registry() const -> const entt::registry & {
    return registry_;
  }

  auto CreateEntity(std::string name = {}) -> entt::entity;
  void DestroyEntity(entt::entity entity);
  void Clear();

  // Instantiates all node templates of a loaded model under a new root entity.
  // Returns the root entity (entt::null when the asset is not ready).
  auto InstantiatePrefab(const AssetRegistry &assets, AssetId model,
                         const LocalTransform &root_transform = {}) -> entt::entity;

  // Collects every entity belonging to a prefab instance.
  [[nodiscard]]
  auto PrefabNodeEntities(entt::entity root) const -> const std::vector<entt::entity> *;

  void ResetPose();
  void SetParent(entt::entity child, entt::entity parent);
  void MarkTransformDirty(entt::entity entity);
  void MarkAllTransformsDirty();

  void SetVisible(entt::entity entity, bool visible);
  [[nodiscard]]
  auto EffectiveVisible(entt::entity entity) const -> bool;

  [[nodiscard]]
  auto WorldMatrix(entt::entity entity) const -> glm::mat4;

  // First active camera entity, or entt::null.
  [[nodiscard]]
  auto FindActiveCamera() const -> entt::entity;

  // Current world-space bounds of visible mesh geometry using prefab assets.
  auto ComputeWorldBounds(const AssetRegistry &assets, glm::vec3 &out_min, glm::vec3 &out_max,
                          bool exclude_from_fit) const -> bool;

 private:
  entt::registry registry_;
  std::uint64_t next_stable_id_ = 1;
};

}  // namespace vkr
