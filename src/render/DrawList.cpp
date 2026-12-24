#include "render/DrawList.hpp"

#include <algorithm>
#include <limits>
#include <span>
#include <utility>

namespace vkr {
namespace {

auto IsMirrored(const glm::mat4 &world) -> bool {
  return glm::determinant(glm::mat3(world)) < 0.0F;
}

void VisitNode(const Scene &scene, const RenderScene &render_scene, std::int32_t node_index,
               const glm::mat4 &view_matrix, const RenderSettings &settings,
               bool wireframe_available, std::vector<DrawItem> &items) {
  if (!scene.NodeVisible(node_index)) {
    return;
  }
  const SceneNodes &nodes = scene.Nodes();
  const auto index = static_cast<std::size_t>(node_index);
  const std::int32_t mesh_index = nodes.mesh[index];
  if (mesh_index >= 0 && static_cast<std::size_t>(mesh_index) < scene.Model().meshes.size()) {
    const Mesh &mesh = scene.Model().meshes[static_cast<std::size_t>(mesh_index)];
    const glm::mat4 &world = nodes.world[index];
    const bool mirrored = IsMirrored(world);
    glm::vec4 center_radius(0.0F, 0.0F, 0.0F, 0.0F);
    glm::vec4 bounds_min(0.0F);
    glm::vec4 bounds_max(0.0F);
    float sort_depth = 0.0F;
    if (mesh.has_bounds) {
      const glm::vec3 bounds_min_local(mesh.bounds_min[0], mesh.bounds_min[1], mesh.bounds_min[2]);
      const glm::vec3 bounds_max_local(mesh.bounds_max[0], mesh.bounds_max[1], mesh.bounds_max[2]);
      const glm::vec3 local_center = (bounds_min_local + bounds_max_local) * 0.5F;
      const float local_radius = glm::length(bounds_max_local - bounds_min_local) * 0.5F;
      const glm::vec3 center = glm::vec3(world * glm::vec4(local_center, 1.0F));
      const float scale =
          std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
                    glm::length(glm::vec3(world[2]))});
      center_radius = glm::vec4(center, local_radius * scale);
      glm::vec3 world_min(std::numeric_limits<float>::max());
      glm::vec3 world_max(std::numeric_limits<float>::lowest());
      for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 p((corner & 1) != 0 ? bounds_max_local.x : bounds_min_local.x,
                          (corner & 2) != 0 ? bounds_max_local.y : bounds_min_local.y,
                          (corner & 4) != 0 ? bounds_max_local.z : bounds_min_local.z);
        const glm::vec3 world_p = glm::vec3(world * glm::vec4(p, 1.0F));
        world_min = glm::min(world_min, world_p);
        world_max = glm::max(world_max, world_p);
      }
      bounds_min = glm::vec4(world_min, 0.0F);
      bounds_max = glm::vec4(world_max, 0.0F);
      sort_depth = (view_matrix * glm::vec4(center, 1.0F)).z;
    }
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
      items.push_back(DrawItem{
          .first_index = primitive.first_index,
          .index_count = primitive.index_count,
          .category = category,
          .instance =
              MakeInstanceData(world, render_scene.MaterialBaseIndex() + primitive.material),
          .center_radius = center_radius,
          .bounds_min = bounds_min,
          .bounds_max = bounds_max,
          .has_bounds = mesh.has_bounds,
          .sort_depth = sort_depth,
      });
    }
  }
  for (const std::int32_t child : nodes.children[index]) {
    VisitNode(scene, render_scene, child, view_matrix, settings, wireframe_available, items);
  }
}

}  // namespace

auto DrawList::Build(const Scene &scene, const RenderScene &render_scene,
                     const glm::mat4 &view_matrix, const RenderSettings &settings,
                     bool wireframe_available) -> void {
  items_.clear();
  category_bases_.fill(0);
  category_counts_.fill(0);
  if (!render_scene.Ready()) {
    return;
  }
  const SceneNodes &nodes = scene.Nodes();
  for (std::size_t i = 0; i < nodes.parent.size(); ++i) {
    if (nodes.parent[i] < 0) {
      VisitNode(scene, render_scene, static_cast<std::int32_t>(i), view_matrix, settings,
                wireframe_available, items_);
    }
  }
  // Counting placement by category so each batch is a contiguous range.
  for (const DrawItem &item : items_) {
    ++category_counts_[static_cast<std::uint32_t>(item.category)];
  }
  std::uint32_t base = 0;
  std::array<std::uint32_t, kCategoryCount> cursors{};
  for (std::uint32_t category = 0; category < kCategoryCount; ++category) {
    category_bases_[category] = base;
    cursors[category] = base;
    base += category_counts_[category];
  }
  std::vector<DrawItem> grouped(items_.size());
  for (const DrawItem &item : items_) {
    grouped[cursors[static_cast<std::uint32_t>(item.category)]++] = item;
  }
  items_ = std::move(grouped);

  // Transparent geometry is blended, so draw it back-to-front (ascending
  // view-space z, i.e. farthest first).
  const std::uint32_t transparent_base =
      category_bases_[static_cast<std::uint32_t>(DrawCategory::kTransparent)];
  const std::uint32_t transparent_count =
      category_counts_[static_cast<std::uint32_t>(DrawCategory::kTransparent)];
  auto transparent_begin = items_.begin() + static_cast<std::ptrdiff_t>(transparent_base);
  std::stable_sort(
      transparent_begin, transparent_begin + static_cast<std::ptrdiff_t>(transparent_count),
      [](const DrawItem &a, const DrawItem &b) { return a.sort_depth < b.sort_depth; });
}

auto DrawList::Write(FrameResources &resources, std::uint32_t slot) -> bool {
  instance_scratch_.clear();
  instance_scratch_.reserve(items_.size());
  cull_item_scratch_.clear();
  cull_item_scratch_.reserve(items_.size());
  for (std::uint32_t i = 0; i < items_.size(); ++i) {
    const DrawItem &item = items_[i];
    instance_scratch_.push_back(item.instance);
    const std::uint32_t category = static_cast<std::uint32_t>(item.category);
    cull_item_scratch_.push_back(CullItem{
        .center_radius = item.center_radius,
        .bounds_min = item.bounds_min,
        .bounds_max = item.bounds_max,
        .index_count = item.index_count,
        .first_index = item.first_index,
        .category = category,
        .local_index = i - category_bases_[category],
        .flags = item.has_bounds ? 0U : kCullFlagNoBounds,
    });
  }
  if (!resources.WriteInstances(slot, std::span<const InstanceData>(instance_scratch_))) {
    return false;
  }
  return resources.WriteCullItems(slot, std::span<const CullItem>(cull_item_scratch_));
}

}  // namespace vkr
