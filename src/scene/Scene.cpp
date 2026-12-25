#include "scene/Scene.hpp"

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

namespace vkr {

void Scene::Instantiate(std::shared_ptr<const ModelData> model) {
  model_ = std::move(model);
  nodes_ = SceneNodes{};
  instances_.clear();
  if (!model_) {
    return;
  }
  const std::size_t count = model_->nodes.size();
  nodes_.parent.resize(count, -1);
  nodes_.local.resize(count);
  nodes_.initial.resize(count);
  nodes_.world.assign(count, glm::mat4(1.0F));
  nodes_.mesh.resize(count, -1);
  nodes_.children.resize(count);
  nodes_.names.resize(count);
  nodes_.flags.resize(count, kFlagVisible | kFlagDirty);
  SceneInstance instance;
  instance.node_map.resize(count);
  for (std::size_t i = 0; i < count; ++i) {
    const NodeTemplate &src = model_->nodes[i];
    nodes_.parent[i] = src.parent;
    nodes_.local[i] = Transform::FromTemplate(src);
    nodes_.initial[i] = nodes_.local[i];
    nodes_.mesh[i] = src.mesh;
    nodes_.children[i] = src.children;
    nodes_.names[i] = src.name;
    if (src.is_camera) {
      nodes_.flags[i] |= kFlagCamera;
    }
    instance.node_map[i] = static_cast<std::int32_t>(i);
  }
  instances_.push_back(std::move(instance));
  UpdateWorldMatrices();
}

auto Scene::AppendInstance(const Transform &root_transform) -> std::int32_t {
  if (!model_ || instances_.empty()) {
    return -1;
  }
  const std::size_t template_count = model_->nodes.size();
  const std::size_t base = nodes_.parent.size();
  // Synthetic root is placed before its template nodes so parents always
  // precede children in the SoA arrays.
  const std::size_t root_slot = base;
  const std::int32_t root_index = static_cast<std::int32_t>(root_slot);
  const std::size_t instance_base = base + 1;
  const std::size_t new_total = base + 1 + template_count;

  nodes_.parent.resize(new_total, -1);
  nodes_.local.resize(new_total);
  nodes_.initial.resize(new_total);
  nodes_.world.resize(new_total, glm::mat4(1.0F));
  nodes_.mesh.resize(new_total, -1);
  nodes_.children.resize(new_total);
  nodes_.names.resize(new_total);
  nodes_.flags.resize(new_total, kFlagVisible | kFlagDirty);

  // Synthetic root wraps the instance's model-root nodes.
  nodes_.parent[root_slot] = -1;
  nodes_.local[root_slot] = root_transform;
  nodes_.initial[root_slot] = root_transform;
  nodes_.mesh[root_slot] = -1;
  nodes_.names[root_slot] = "Instance " + std::to_string(instances_.size());
  nodes_.flags[root_slot] = kFlagVisible | kFlagDirty;

  SceneInstance instance;
  instance.node_map.resize(template_count);
  for (std::size_t i = 0; i < template_count; ++i) {
    const NodeTemplate &src = model_->nodes[i];
    const std::size_t scene_index = instance_base + i;
    const std::int32_t scene_index_i = static_cast<std::int32_t>(scene_index);
    instance.node_map[i] = scene_index_i;
    nodes_.local[scene_index] = Transform::FromTemplate(src);
    nodes_.initial[scene_index] = nodes_.local[scene_index];
    nodes_.mesh[scene_index] = src.mesh;
    nodes_.names[scene_index] = src.name;
    nodes_.flags[scene_index] = kFlagVisible | kFlagDirty;
    if (src.parent < 0) {
      nodes_.parent[scene_index] = root_index;
      nodes_.children[root_slot].push_back(scene_index_i);
    } else {
      nodes_.parent[scene_index] = static_cast<std::int32_t>(instance_base) + src.parent;
    }
    for (const std::int32_t child : src.children) {
      nodes_.children[scene_index].push_back(static_cast<std::int32_t>(instance_base) + child);
    }
  }
  const std::int32_t instance_index = static_cast<std::int32_t>(instances_.size());
  instances_.push_back(std::move(instance));
  UpdateWorldMatrices();
  return instance_index;
}

void Scene::SetNodeVisible(std::int32_t node, bool visible) {
  if (node < 0 || static_cast<std::size_t>(node) >= nodes_.flags.size()) {
    return;
  }
  std::uint8_t &flags = nodes_.flags[static_cast<std::size_t>(node)];
  if (visible) {
    flags |= kFlagVisible;
  } else {
    flags &= static_cast<std::uint8_t>(~kFlagVisible);
  }
}

void Scene::SetLocal(std::int32_t node, const Transform &local) {
  if (node < 0 || static_cast<std::size_t>(node) >= nodes_.local.size()) {
    return;
  }
  nodes_.local[static_cast<std::size_t>(node)] = local;
  MarkDirty(node);
}

void Scene::MarkDirty(std::int32_t node) {
  if (node < 0 || static_cast<std::size_t>(node) >= nodes_.flags.size()) {
    return;
  }
  // Depth-first stack over this node and its children.
  std::vector<std::int32_t> stack;
  stack.push_back(node);
  while (!stack.empty()) {
    const std::int32_t current = stack.back();
    stack.pop_back();
    if (current < 0 || static_cast<std::size_t>(current) >= nodes_.flags.size()) {
      continue;
    }
    const auto index = static_cast<std::size_t>(current);
    nodes_.flags[index] |= kFlagDirty;
    for (const std::int32_t child : nodes_.children[index]) {
      stack.push_back(child);
    }
  }
}

void Scene::MarkAllDirty() {
  for (std::uint8_t &flags : nodes_.flags) {
    flags |= kFlagDirty;
  }
}

void Scene::UpdateWorldMatrices() {
  const std::size_t count = nodes_.parent.size();
  for (std::size_t i = 0; i < count; ++i) {
    if ((nodes_.flags[i] & kFlagDirty) == 0) {
      continue;
    }
    const glm::mat4 local = nodes_.local[i].Matrix();
    const std::int32_t parent = nodes_.parent[i];
    nodes_.world[i] = parent >= 0 ? nodes_.world[static_cast<std::size_t>(parent)] * local : local;
    nodes_.flags[i] &= static_cast<std::uint8_t>(~kFlagDirty);
  }
}

void Scene::ResetPose() {
  nodes_.local = nodes_.initial;
  MarkAllDirty();
  UpdateWorldMatrices();
}

auto Scene::ComputeWorldBounds(glm::vec3 &out_min, glm::vec3 &out_max, bool exclude_from_fit) const
    -> bool {
  out_min = glm::vec3(std::numeric_limits<float>::max());
  out_max = glm::vec3(std::numeric_limits<float>::lowest());
  if (!model_) {
    return false;
  }
  const std::size_t count = nodes_.parent.size();
  std::vector<std::uint8_t> visible(count, 0);
  bool found = false;
  for (std::size_t i = 0; i < count; ++i) {
    const std::int32_t parent = nodes_.parent[i];
    const bool parent_visible = parent < 0
                                || (static_cast<std::size_t>(parent) < count
                                    && visible[static_cast<std::size_t>(parent)] != 0);
    visible[i] =
        static_cast<std::uint8_t>(NodeVisible(static_cast<std::int32_t>(i)) && parent_visible);
    if (visible[i] == 0) {
      continue;
    }
    const std::int32_t mesh_index = nodes_.mesh[i];
    if (mesh_index < 0 || static_cast<std::size_t>(mesh_index) >= model_->meshes.size()) {
      continue;
    }
    const Mesh &mesh = model_->meshes[static_cast<std::size_t>(mesh_index)];
    const glm::mat4 &world = nodes_.world[i];
    for (const MeshPrimitive &primitive : mesh.primitives) {
      if (!primitive.has_bounds) {
        continue;
      }
      if (exclude_from_fit && primitive.excluded_from_fit) {
        continue;
      }
      for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 local(
            (corner & 1) != 0 ? primitive.bounds_max[0] : primitive.bounds_min[0],
            (corner & 2) != 0 ? primitive.bounds_max[1] : primitive.bounds_min[1],
            (corner & 4) != 0 ? primitive.bounds_max[2] : primitive.bounds_min[2]);
        const glm::vec3 world_point = glm::vec3(world * glm::vec4(local, 1.0F));
        out_min = glm::min(out_min, world_point);
        out_max = glm::max(out_max, world_point);
        found = true;
      }
    }
  }
  return found;
}

}  // namespace vkr
