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

auto MakePrimitiveBounds(const RenderWorld::GpuMeshPrimitive &primitive,
                         const glm::mat4 &world, const glm::mat4 &view_matrix,
                         glm::vec4 &center_radius, glm::vec4 &bounds_min, glm::vec4 &bounds_max,
                         float &sort_depth) -> bool {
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

auto DrawList::Build(const RenderWorld &render_world, const glm::mat4 &view_matrix,
                     const RenderSettings &settings, bool wireframe_available) -> void {
  items_.clear();
  category_counts_.fill(0);
  const std::uint32_t high_water = render_world.ObjectHighWater();
  items_.assign(high_water, DrawItem{});
  const auto &instance_slots = render_world.Instances().Slots();
  for (std::uint32_t instance_index = 0; instance_index < instance_slots.size();
       ++instance_index) {
    const auto &entry = instance_slots[instance_index];
    if (!entry.alive) {
      continue;
    }
    const RenderWorld::InstanceSlot &instance = entry.value;
    const RenderWorld::MeshSlot *mesh = render_world.Meshes().Get(instance.mesh);
    if (mesh == nullptr) {
      continue;
    }
    const InstanceHandle instance_handle{.index = instance_index, .generation = entry.generation};
    const glm::mat4 &world = instance.transform;
    const bool mirrored = IsMirrored(world);
    const bool active = instance.visible && mesh->uploaded;
    for (std::size_t primitive_index = 0; primitive_index < mesh->primitives.size();
         ++primitive_index) {
      if (primitive_index >= instance.object_slots.size()) {
        break;
      }
      const std::uint32_t object_slot = instance.object_slots[primitive_index];
      if (object_slot >= items_.size()) {
        continue;
      }
      const RenderWorld::GpuMeshPrimitive &primitive = mesh->primitives[primitive_index];
      const MaterialHandle material_handle =
          render_world.Materials().Contains(instance.material_override) ? instance.material_override
                                                                        : primitive.material;
      const RenderWorld::GpuMaterialInfo *material =
          render_world.Materials().Get(material_handle);
      const AlphaMode alpha_mode =
          material != nullptr ? material->alpha_mode : AlphaMode::kOpaque;
      const bool double_sided = material != nullptr && material->double_sided;
      DrawCategory category = DrawCategory::kOpaque;
      if (alpha_mode == AlphaMode::kBlend) {
        category = DrawCategory::kTransparent;
      } else if (settings.wireframe && wireframe_available) {
        category = DrawCategory::kWireframe;
      } else if (double_sided) {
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
      DrawItem &item = items_[object_slot];
      item.first_index = mesh->index_offset + primitive.first_index;
      item.index_count = primitive.index_count;
      item.vertex_offset = static_cast<std::int32_t>(mesh->vertex_offset);
      item.category = category;
      item.instance = MakeInstanceData(world, render_world.MaterialTableIndex(material_handle));
      item.center_radius = center_radius;
      item.bounds_min = bounds_min;
      item.bounds_max = bounds_max;
      item.has_bounds = has_bounds;
      item.excluded_from_fit = primitive.excluded_from_fit;
      item.active = active;
      item.sort_depth = sort_depth;
      item.transparent_index = 0;
      item.instance_handle = instance_handle;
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

auto DrawList::Write(RenderWorld &render_world, std::uint32_t slot) -> bool {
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
    if (item.excluded_from_fit) {
      flags |= kCullFlagNoShadowCast;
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
        .vertex_offset = item.vertex_offset,
    };
  }
  if (!render_world.WriteInstances(slot, std::span<const InstanceData>(instance_scratch_))) {
    return false;
  }
  return render_world.WriteCullItems(slot, std::span<const CullItem>(cull_item_scratch_));
}

}  // namespace vkr
