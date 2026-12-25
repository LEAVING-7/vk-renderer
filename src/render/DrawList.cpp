#include "render/DrawList.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <span>
#include <vector>

namespace vkr {
namespace {

auto IsMirrored(const glm::mat4 &world) -> bool {
  return glm::determinant(glm::mat3(world)) < 0.0F;
}

auto MakePrimitiveBounds(const MeshPrimitive &primitive, const glm::mat4 &world,
                         const glm::mat4 &view_matrix, glm::vec4 &center_radius,
                         glm::vec4 &bounds_min, glm::vec4 &bounds_max, float &sort_depth) -> bool {
  if (!primitive.has_bounds) {
    return false;
  }
  const glm::vec3 local_min(primitive.bounds_min[0], primitive.bounds_min[1],
                            primitive.bounds_min[2]);
  const glm::vec3 local_max(primitive.bounds_max[0], primitive.bounds_max[1],
                            primitive.bounds_max[2]);
  const glm::vec3 local_center = (local_min + local_max) * 0.5F;
  const float local_radius = glm::length(local_max - local_min) * 0.5F;
  const glm::vec3 center = glm::vec3(world * glm::vec4(local_center, 1.0F));
  const float scale = std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
                                glm::length(glm::vec3(world[2]))});
  center_radius = glm::vec4(center, local_radius * scale);
  glm::vec3 world_min(std::numeric_limits<float>::max());
  glm::vec3 world_max(std::numeric_limits<float>::lowest());
  for (int corner = 0; corner < 8; ++corner) {
    const glm::vec3 p((corner & 1) != 0 ? local_max.x : local_min.x,
                      (corner & 2) != 0 ? local_max.y : local_min.y,
                      (corner & 4) != 0 ? local_max.z : local_min.z);
    const glm::vec3 world_p = glm::vec3(world * glm::vec4(p, 1.0F));
    world_min = glm::min(world_min, world_p);
    world_max = glm::max(world_max, world_p);
  }
  bounds_min = glm::vec4(world_min, 0.0F);
  bounds_max = glm::vec4(world_max, 0.0F);
  sort_depth = (view_matrix * glm::vec4(center, 1.0F)).z;
  return true;
}

}  // namespace

auto DrawList::Build(const Scene &scene, const RenderScene &render_scene,
                     const glm::mat4 &view_matrix, const RenderSettings &settings,
                     bool wireframe_available) -> void {
  items_.clear();
  category_counts_.fill(0);
  if (!render_scene.Ready()) {
    return;
  }
  const SceneNodes &nodes = scene.Nodes();
  const std::size_t node_count = nodes.parent.size();
  std::vector<std::uint8_t> visible(node_count, 0);
  for (std::size_t i = 0; i < node_count; ++i) {
    const std::int32_t parent = nodes.parent[i];
    const bool parent_visible = parent < 0
                                || (static_cast<std::size_t>(parent) < node_count
                                    && visible[static_cast<std::size_t>(parent)] != 0);
    visible[i] = static_cast<std::uint8_t>(scene.NodeVisible(static_cast<std::int32_t>(i))
                                           && parent_visible);
    const std::int32_t mesh_index = nodes.mesh[i];
    if (mesh_index < 0 || static_cast<std::size_t>(mesh_index) >= scene.Model().meshes.size()) {
      continue;
    }
    const Mesh &mesh = scene.Model().meshes[static_cast<std::size_t>(mesh_index)];
    const glm::mat4 &world = nodes.world[i];
    const bool mirrored = IsMirrored(world);
    const bool active = visible[i] != 0;
    for (const MeshPrimitive &primitive : mesh.primitives) {
      const GpuMaterial &material = render_scene.Materials()[std::min<std::size_t>(
          primitive.material,
          render_scene.Materials().empty() ? 0U : render_scene.Materials().size() - 1)];
      DrawCategory category = DrawCategory::kOpaque;
      if (material.alpha_mode == AlphaMode::kBlend) {
        category = DrawCategory::kTransparent;
      } else if (settings.wireframe && wireframe_available) {
        category = DrawCategory::kWireframe;
      } else if (material.double_sided) {
        category = DrawCategory::kDoubleSided;
      } else if (mirrored) {
        category = DrawCategory::kMirrored;
      }
      glm::vec4 center_radius(0.0F);
      glm::vec4 bounds_min(0.0F);
      glm::vec4 bounds_max(0.0F);
      float sort_depth = 0.0F;
      const bool has_bounds = MakePrimitiveBounds(primitive, world, view_matrix, center_radius,
                                                  bounds_min, bounds_max, sort_depth);
      items_.push_back(DrawItem{
          .first_index = primitive.first_index,
          .index_count = primitive.index_count,
          .category = category,
          .instance =
              MakeInstanceData(world, render_scene.MaterialBaseIndex() + primitive.material),
          .center_radius = center_radius,
          .bounds_min = bounds_min,
          .bounds_max = bounds_max,
          .has_bounds = has_bounds,
          .active = active,
          .sort_depth = sort_depth,
          .transparent_index = 0,
      });
      if (active) {
        ++category_counts_[static_cast<std::uint32_t>(category)];
      }
    }
  }

  // Transparent geometry is blended, so sort active transparent objects
  // back-to-front (ascending view-space z) while keeping object IDs fixed.
  std::vector<std::uint32_t> transparent_ids;
  transparent_ids.reserve(category_counts_[static_cast<std::uint32_t>(DrawCategory::kTransparent)]);
  for (std::uint32_t i = 0; i < items_.size(); ++i) {
    if (items_[i].active && items_[i].category == DrawCategory::kTransparent) {
      transparent_ids.push_back(i);
    }
  }
  std::stable_sort(transparent_ids.begin(), transparent_ids.end(),
                   [this](std::uint32_t a, std::uint32_t b) {
                     return items_[a].sort_depth < items_[b].sort_depth;
                   });
  for (std::uint32_t order = 0; order < transparent_ids.size(); ++order) {
    items_[transparent_ids[order]].transparent_index = order;
  }
}

auto DrawList::Write(RenderScene &render_scene, std::uint32_t slot) -> bool {
  instance_scratch_.resize(items_.size());
  cull_item_scratch_.resize(items_.size());
  for (std::uint32_t i = 0; i < items_.size(); ++i) {
    const DrawItem &item = items_[i];
    instance_scratch_[i] = item.instance;
    const std::uint32_t category = static_cast<std::uint32_t>(item.category);
    std::uint32_t flags = item.has_bounds ? 0U : kCullFlagNoBounds;
    if (!item.active) {
      flags |= kCullFlagInactive;
    }
    cull_item_scratch_[i] = CullItem{
        .center_radius = item.center_radius,
        .bounds_min = item.bounds_min,
        .bounds_max = item.bounds_max,
        .index_count = item.index_count,
        .first_index = item.first_index,
        .category = category,
        .local_index = item.category == DrawCategory::kTransparent ? item.transparent_index : 0U,
        .flags = flags,
    };
  }
  if (!render_scene.WriteInstances(slot, std::span<const InstanceData>(instance_scratch_))) {
    return false;
  }
  return render_scene.WriteCullItems(slot, std::span<const CullItem>(cull_item_scratch_));
}

}  // namespace vkr
