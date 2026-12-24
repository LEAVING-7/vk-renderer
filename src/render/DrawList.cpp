#include "render/DrawList.hpp"

#include <algorithm>
#include <span>
#include <utility>

namespace vkr {
namespace {

auto IsMirrored(const glm::mat4 &world) -> bool {
  return glm::determinant(glm::mat3(world)) < 0.0F;
}

void VisitNode(const Scene &scene, const RenderScene &render_scene, std::int32_t node_index,
               const std::array<Frustum, kShadowCascadeCount> &shadow_frusta,
               const Frustum &camera_frustum, const glm::mat4 &view_matrix,
               const RenderSettings &settings, bool wireframe_available,
               std::vector<DrawItem> &items) {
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
    bool camera_visible = true;
    bool shadow_visible = true;
    float sort_depth = 0.0F;
    if (mesh.has_bounds) {
      const glm::vec3 bounds_min(mesh.bounds_min[0], mesh.bounds_min[1], mesh.bounds_min[2]);
      const glm::vec3 bounds_max(mesh.bounds_max[0], mesh.bounds_max[1], mesh.bounds_max[2]);
      const glm::vec3 local_center = (bounds_min + bounds_max) * 0.5F;
      const float local_radius = glm::length(bounds_max - bounds_min) * 0.5F;
      const glm::vec3 center = glm::vec3(world * glm::vec4(local_center, 1.0F));
      const float scale =
          std::max({glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])),
                    glm::length(glm::vec3(world[2]))});
      const float radius = local_radius * scale;
      camera_visible = camera_frustum.Intersects(center, radius);
      shadow_visible = false;
      for (const Frustum &frustum : shadow_frusta) {
        if (frustum.Intersects(center, radius)) {
          shadow_visible = true;
          break;
        }
      }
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
          .camera_visible = camera_visible,
          .shadow_visible = shadow_visible,
          .sort_depth = sort_depth,
      });
    }
  }
  for (const std::int32_t child : nodes.children[index]) {
    VisitNode(scene, render_scene, child, shadow_frusta, camera_frustum, view_matrix, settings,
              wireframe_available, items);
  }
}

}  // namespace

auto DrawList::Build(const Scene &scene, const RenderScene &render_scene,
                     const std::array<Frustum, kShadowCascadeCount> &shadow_frusta,
                     const Frustum &camera_frustum, const glm::mat4 &view_matrix,
                     const RenderSettings &settings, bool wireframe_available) -> void {
  items_.clear();
  category_bases_.fill(0);
  category_counts_.fill(0);
  visible_counts_.fill(0);
  shadow_visible_count_ = 0;
  camera_draw_calls_ = 0;
  visible_triangles_ = 0;
  if (!render_scene.Ready()) {
    return;
  }
  const SceneNodes &nodes = scene.Nodes();
  for (std::size_t i = 0; i < nodes.parent.size(); ++i) {
    if (nodes.parent[i] < 0) {
      VisitNode(scene, render_scene, static_cast<std::int32_t>(i), shadow_frusta, camera_frustum,
                view_matrix, settings, wireframe_available, items_);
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

  for (const DrawItem &item : items_) {
    if (item.camera_visible) {
      ++visible_counts_[static_cast<std::uint32_t>(item.category)];
      ++camera_draw_calls_;
      visible_triangles_ += item.index_count / 3;
    }
    if (item.category != DrawCategory::kTransparent && item.shadow_visible) {
      ++shadow_visible_count_;
    }
  }
}

auto DrawList::Write(FrameResources &resources, std::uint32_t slot) -> bool {
  instance_scratch_.clear();
  instance_scratch_.reserve(items_.size());
  for (const DrawItem &item : items_) {
    instance_scratch_.push_back(item.instance);
  }
  if (!resources.WriteInstances(slot, std::span<const InstanceData>(instance_scratch_))) {
    return false;
  }
  const auto write_args = [&](std::uint32_t arg_index, std::uint32_t begin, std::uint32_t end,
                              bool shadow_filter) -> bool {
    arg_scratch_.clear();
    for (std::uint32_t i = begin; i < end; ++i) {
      const DrawItem &item = items_[i];
      if (shadow_filter ? !item.shadow_visible : !item.camera_visible) {
        continue;
      }
      arg_scratch_.push_back(VkDrawIndexedIndirectCommand{
          .indexCount = item.index_count,
          .instanceCount = 1,
          .firstIndex = item.first_index,
          .vertexOffset = 0,
          .firstInstance = i,
      });
    }
    return resources.WriteIndirectArgs(slot, arg_index,
                                       std::span<const VkDrawIndexedIndirectCommand>(arg_scratch_));
  };
  for (std::uint32_t category = 0; category < kCategoryCount; ++category) {
    const std::uint32_t begin = category_bases_[category];
    if (!write_args(category, begin, begin + category_counts_[category], false)) {
      return false;
    }
  }
  const std::uint32_t opaque_end =
      category_bases_[static_cast<std::uint32_t>(DrawCategory::kTransparent)];
  return write_args(FrameResources::kShadowArgIndex, 0, opaque_end, true);
}

}  // namespace vkr
