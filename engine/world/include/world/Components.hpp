#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "asset/AssetId.hpp"
#include "core/Handle.hpp"
#include "render/RenderWorld.hpp"
#include "world/Transform.hpp"

#include <entt/entt.hpp>

#include <glm/glm.hpp>

namespace vkr {

// Stable id for serialization and cross-entity references. entt::entity ids
// are runtime-only and never written to disk.
struct StableId {
  std::uint64_t value = 0;
};

struct Name {
  std::string value;
};

struct Parent {
  entt::entity value = entt::null;
};

struct Children {
  std::vector<entt::entity> value;
};

struct Visibility {
  bool visible = true;
};

struct WorldTransform {
  glm::mat4 current{1.0F};
};

// Tag placed on a node whose local transform changed; TransformSystem clears
// it after recomputing the subtree in depth order.
struct DirtyTransform {};

// References a mesh sub-asset. `material` optionally overrides every primitive
// material of the mesh.
struct MeshRenderer {
  AssetId mesh{};
  AssetId material{};
};

// Runtime-only bridge to RenderWorld; never serialized.
struct RenderProxy {
  InstanceHandle instance{};
};

// Per-node metadata linking prefab nodes back to their owning prefab root and
// source node index (animation channels and pose reset use this mapping).
struct PrefabNode {
  entt::entity root = entt::null;
  std::int32_t node_index = -1;
  LocalTransform initial{};
};

// Marks a prefab instance root and maps glTF node indices to entities.
struct PrefabRoot {
  AssetId asset{};
  std::vector<entt::entity> node_entities;
};

struct CameraComponent {
  bool valid = false;
  float yfov = 0.785398F;
  float znear = 0.1F;
  float zfar = 1000.0F;
};

// Editable directional light; RenderSync converts azimuth/elevation/intensity
// into a RenderWorld light description (feeds the cascaded shadow map path).
struct DirectionalLight {
  float azimuth_deg = 40.0F;
  float elevation_deg = 55.0F;
  float intensity = 5.0F;
  bool active = true;
};

// Omnidirectional local light positioned at the owning entity's world
// transform. Intensity is in candela-like units with inverse-square falloff.
struct PointLight {
  float color[3] = {1.0F, 1.0F, 1.0F};
  float intensity = 50.0F;
  float range = 10.0F;
  bool active = true;
};

// Cone-shaped local light positioned at the owning entity's world transform
// and emitting along its local -Z axis.
struct SpotLight {
  float color[3] = {1.0F, 1.0F, 1.0F};
  float intensity = 80.0F;
  float range = 15.0F;
  float inner_angle_deg = 18.0F;
  float outer_angle_deg = 35.0F;
  bool active = true;
};

}  // namespace vkr
