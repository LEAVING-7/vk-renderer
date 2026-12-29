#include "world/World.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <vector>

#include "asset/AssetRegistry.hpp"
#include "world/TransformSystem.hpp"

namespace vkr {

auto World::CreateEntity(std::string name) -> entt::entity {
  const entt::entity entity = registry_.create();
  registry_.emplace<Name>(entity, Name{.value = std::move(name)});
  registry_.emplace<StableId>(entity, StableId{.value = next_stable_id_++});
  registry_.emplace<LocalTransform>(entity);
  registry_.emplace<WorldTransform>(entity);
  registry_.emplace<Visibility>(entity, Visibility{.visible = true});
  registry_.emplace<DirtyTransform>(entity);
  return entity;
}

void World::DestroyEntity(entt::entity entity) {
  if (!registry_.valid(entity)) {
    return;
  }
  std::vector<entt::entity> children;
  if (const Children *child_component = registry_.try_get<Children>(entity);
      child_component != nullptr) {
    children = child_component->value;
  }
  for (const entt::entity child : children) {
    if (registry_.valid(child)) {
      DestroyEntity(child);
    }
  }
  if (const Parent *parent = registry_.try_get<Parent>(entity);
      parent != nullptr && registry_.valid(parent->value)) {
    if (Children *siblings = registry_.try_get<Children>(parent->value); siblings != nullptr) {
      auto &list = siblings->value;
      list.erase(std::remove(list.begin(), list.end(), entity), list.end());
    }
  }
  registry_.destroy(entity);
}

void World::Clear() {
  registry_.clear();
  next_stable_id_ = 1;
}

auto World::InstantiatePrefab(const AssetRegistry &assets, AssetId model,
                              const LocalTransform &root_transform) -> entt::entity {
  const ModelData *data = assets.Model(model);
  if (data == nullptr) {
    return entt::null;
  }
  std::string root_name = data->source_path;
  if (const std::size_t slash = root_name.find_last_of("/\\"); slash != std::string::npos) {
    root_name = root_name.substr(slash + 1);
  }
  const entt::entity root = CreateEntity(root_name.empty() ? "Model" : root_name);
  registry_.get<LocalTransform>(root) = root_transform;

  const std::size_t node_count = data->nodes.size();
  const entt::entity null_entity = entt::null;
  std::vector<entt::entity> node_entities(node_count, null_entity);
  for (std::size_t i = 0; i < node_count; ++i) {
    const NodeTemplate &src = data->nodes[i];
    const entt::entity entity = CreateEntity(src.name);
    const LocalTransform local = LocalTransform::FromNodeTemplate(src);
    registry_.get<LocalTransform>(entity) = local;
    registry_.emplace<PrefabNode>(entity, PrefabNode{.root = root,
                                                     .node_index = static_cast<std::int32_t>(i),
                                                     .initial = local});
    if (src.mesh >= 0 && static_cast<std::size_t>(src.mesh) < data->meshes.size()) {
      registry_.emplace<MeshRenderer>(
          entity, MeshRenderer{.mesh = assets.MeshId(model, static_cast<std::uint32_t>(src.mesh)),
                               .material = {}});
    }
    if (src.is_camera) {
      CameraComponent camera;
      camera.valid = true;
      if (data->camera.valid) {
        camera.yfov = data->camera.yfov;
        camera.znear = data->camera.znear;
        camera.zfar = data->camera.zfar;
      }
      registry_.emplace<CameraComponent>(entity, camera);
    }
    node_entities[i] = entity;
  }
  PrefabRoot prefab_root;
  prefab_root.asset = model;
  prefab_root.node_entities = node_entities;
  registry_.emplace<PrefabRoot>(root, std::move(prefab_root));

  for (std::size_t i = 0; i < node_count; ++i) {
    const NodeTemplate &src = data->nodes[i];
    const entt::entity entity = node_entities[i];
    entt::entity parent = root;
    if (src.parent >= 0 && static_cast<std::size_t>(src.parent) < node_count) {
      parent = node_entities[static_cast<std::size_t>(src.parent)];
    }
    registry_.emplace<Parent>(entity, Parent{.value = parent});
    registry_.get_or_emplace<Children>(parent).value.push_back(entity);
  }
  TransformSystem{}.Propagate(*this);
  return root;
}

auto World::PrefabNodeEntities(entt::entity root) const -> const std::vector<entt::entity> * {
  const PrefabRoot *prefab = registry_.try_get<PrefabRoot>(root);
  return prefab != nullptr ? &prefab->node_entities : nullptr;
}

void World::ResetPose() {
  for (const entt::entity entity : registry_.view<PrefabNode, LocalTransform>()) {
    const PrefabNode &node = registry_.get<PrefabNode>(entity);
    registry_.get<LocalTransform>(entity) = node.initial;
    MarkTransformDirty(entity);
  }
}

void World::SetParent(entt::entity child, entt::entity parent) {
  if (!registry_.valid(child) || !registry_.valid(parent) || child == parent) {
    return;
  }
  // Reject cycles: walking up from `parent` must never reach `child`.
  for (entt::entity ancestor = parent; registry_.valid(ancestor);) {
    if (ancestor == child) {
      return;
    }
    const Parent *parent_component = registry_.try_get<Parent>(ancestor);
    ancestor = parent_component != nullptr ? parent_component->value : entt::entity{entt::null};
  }
  if (const Parent *old_parent = registry_.try_get<Parent>(child);
      old_parent != nullptr && registry_.valid(old_parent->value)) {
    if (Children *siblings = registry_.try_get<Children>(old_parent->value); siblings != nullptr) {
      auto &list = siblings->value;
      list.erase(std::remove(list.begin(), list.end(), child), list.end());
    }
  }
  registry_.emplace_or_replace<Parent>(child, Parent{.value = parent});
  auto &children = registry_.get_or_emplace<Children>(parent).value;
  if (std::find(children.begin(), children.end(), child) == children.end()) {
    children.push_back(child);
  }
  MarkTransformDirty(child);
}

void World::MarkTransformDirty(entt::entity entity) {
  if (!registry_.valid(entity)) {
    return;
  }
  std::vector<entt::entity> stack;
  stack.push_back(entity);
  while (!stack.empty()) {
    const entt::entity current = stack.back();
    stack.pop_back();
    if (!registry_.valid(current)) {
      continue;
    }
    registry_.emplace_or_replace<DirtyTransform>(current);
    if (const Children *children = registry_.try_get<Children>(current); children != nullptr) {
      for (const entt::entity child : children->value) {
        stack.push_back(child);
      }
    }
  }
}

void World::MarkAllTransformsDirty() {
  for (const entt::entity entity : registry_.view<LocalTransform>()) {
    registry_.emplace_or_replace<DirtyTransform>(entity);
  }
}

void World::SetVisible(entt::entity entity, bool visible) {
  if (!registry_.valid(entity)) {
    return;
  }
  if (Visibility *component = registry_.try_get<Visibility>(entity); component != nullptr) {
    component->visible = visible;
  } else {
    registry_.emplace<Visibility>(entity, Visibility{.visible = visible});
  }
}

auto World::EffectiveVisible(entt::entity entity) const -> bool {
  entt::entity current = entity;
  int guard = 0;
  while (registry_.valid(current) && guard++ < 4096) {
    if (const Visibility *visibility = registry_.try_get<Visibility>(current);
        visibility != nullptr && !visibility->visible) {
      return false;
    }
    const Parent *parent = registry_.try_get<Parent>(current);
    if (parent == nullptr || !registry_.valid(parent->value)) {
      break;
    }
    current = parent->value;
  }
  return registry_.valid(entity);
}

auto World::WorldMatrix(entt::entity entity) const -> glm::mat4 {
  if (const WorldTransform *transform = registry_.try_get<WorldTransform>(entity);
      transform != nullptr) {
    return transform->current;
  }
  return glm::mat4(1.0F);
}

auto World::FindActiveCamera() const -> entt::entity {
  for (const entt::entity entity : registry_.view<CameraComponent>()) {
    const CameraComponent &camera = registry_.get<CameraComponent>(entity);
    if (camera.valid) {
      return entity;
    }
  }
  return entt::null;
}

auto World::ComputeWorldBounds(const AssetRegistry &assets, glm::vec3 &out_min, glm::vec3 &out_max,
                               bool exclude_from_fit) const -> bool {
  out_min = glm::vec3(std::numeric_limits<float>::max());
  out_max = glm::vec3(std::numeric_limits<float>::lowest());
  bool found = false;
  for (const entt::entity entity : registry_.view<MeshRenderer, WorldTransform>()) {
    if (!EffectiveVisible(entity)) {
      continue;
    }
    const MeshRenderer &renderer = registry_.get<MeshRenderer>(entity);
    const ModelData *model = nullptr;
    std::uint32_t mesh_index = 0;
    if (!assets.ResolveMesh(renderer.mesh, model, mesh_index)) {
      continue;
    }
    const Mesh &mesh = model->meshes[mesh_index];
    const glm::mat4 &world = registry_.get<WorldTransform>(entity).current;
    for (const MeshPrimitive &primitive : mesh.primitives) {
      if (!primitive.has_bounds || (exclude_from_fit && primitive.excluded_from_fit)) {
        continue;
      }
      for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 local((corner & 1) != 0 ? primitive.bounds_max[0] : primitive.bounds_min[0],
                              (corner & 2) != 0 ? primitive.bounds_max[1] : primitive.bounds_min[1],
                              (corner & 4) != 0 ? primitive.bounds_max[2] : primitive.bounds_min[2]);
        const glm::vec3 point = glm::vec3(world * glm::vec4(local, 1.0F));
        out_min = glm::min(out_min, point);
        out_max = glm::max(out_max, point);
        found = true;
      }
    }
  }
  return found;
}

}  // namespace vkr
