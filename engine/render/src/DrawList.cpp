#include "render/DrawList.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <span>
#include <vector>

namespace vkr {
namespace {

auto IsMirrored(const glm::mat4 &world) -> bool {
  return glm::determinant(glm::mat3(world)) < 0.0F;
}

auto MakePrimitiveBounds(const RenderWorld::GpuMeshPrimitive &primitive, const glm::mat4 &world,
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

struct TempItemInfo {
  BucketKey gbuffer_key{};
  BucketKey shadow_key{};
  BucketKey forward_key{};
  bool has_gbuffer = false;
  bool has_shadow = false;
  bool has_forward_opaque = false;
  bool forward_blend = false;
};

struct BucketBuild {
  std::uint32_t capacity = 0;
  std::uint32_t bucket_index = kNoBucket;
};

}  // namespace

auto DrawList::Build(const RenderWorld &render_world, const glm::mat4 &view_matrix,
                     const RenderSettings &settings, bool /*wireframe_available*/) -> void {
  items_.clear();
  buckets_.clear();
  gpu_buckets_.clear();
  header_ = {};
  total_command_capacity_ = 0;
  total_count_capacity_ = 0;

  const std::uint32_t high_water = render_world.ObjectHighWater();
  (void)settings;
  items_.assign(high_water, DrawItem{});
  std::vector<TempItemInfo> temp(items_.size());
  const MaterialRegistry &registry = render_world.MaterialTypes();
  const MaterialTypeId pbr_type = render_world.PbrMaterialType();

  const auto &instance_slots = render_world.Instances().Slots();
  for (std::uint32_t instance_index = 0; instance_index < instance_slots.size(); ++instance_index) {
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
      const RenderWorld::GpuMaterialInfo *material = render_world.Materials().Get(material_handle);
      const MaterialTypeId material_type = material != nullptr ? material->type : pbr_type;
      const BlendMode blend = material != nullptr ? material->blend : BlendMode::kOpaque;
      const bool double_sided = material != nullptr && material->double_sided;
      const MaterialTypeInfo *type_info = registry.Get(material_type);
      const bool forward_path = type_info != nullptr && type_info->path == ShadingPath::kForward;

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
      item.bucket_ids = {kNoBucket, kNoBucket, kNoBucket};
      item.local_index = 0;
      item.instance = MakeInstanceData(world, render_world.MaterialTableIndex(material_handle),
                                       instance.custom);
      item.center_radius = center_radius;
      item.bounds_min = bounds_min;
      item.bounds_max = bounds_max;
      item.has_bounds = has_bounds;
      item.excluded_from_fit = primitive.excluded_from_fit;
      item.active = active;
      item.sort_depth = sort_depth;
      item.transparent_index = 0;
      item.instance_handle = instance_handle;
      if (!active) {
        continue;
      }
      const bool transparent = blend == BlendMode::kBlend;
      const BucketCull cull = (transparent || double_sided) ? BucketCull::kNone : BucketCull::kBack;
      TempItemInfo &info = temp[object_slot];
      if (forward_path || transparent) {
        info.forward_key = BucketKey{
            .material_type = material_type,
            .blend = blend,
            .cull = transparent ? BucketCull::kNone : cull,
            .mirrored = !transparent && mirrored,
        };
        if (transparent) {
          info.forward_blend = true;
        } else {
          info.has_forward_opaque = true;
        }
      } else {
        info.gbuffer_key = BucketKey{
            .material_type = material_type,
            .blend = blend,
            .cull = cull,
            .mirrored = !double_sided && mirrored,
        };
        info.has_gbuffer = true;
      }

      if (!transparent && !primitive.excluded_from_fit) {
        const bool needs_variant =
            type_info != nullptr
            && (type_info->NeedsShadowVariant() || blend == BlendMode::kMasked);
        info.shadow_key = needs_variant
                              ? BucketKey{
                                    .material_type = material_type,
                                    .blend = blend,
                                    .cull = BucketCull::kNone,
                                    .mirrored = false,
                                }
                              : BucketKey{};
        info.has_shadow = true;
      }
    }
  }

  std::map<BucketKey, BucketBuild, BucketKeyLess> gbuffer_map;
  std::map<BucketKey, BucketBuild, BucketKeyLess> forward_opaque_map;
  std::map<BucketKey, BucketBuild, BucketKeyLess> shadow_map;
  std::vector<std::uint32_t> forward_blend_items;
  for (std::uint32_t i = 0; i < items_.size(); ++i) {
    if (!items_[i].active) {
      continue;
    }
    const TempItemInfo &info = temp[i];
    if (info.has_gbuffer) {
      ++gbuffer_map[info.gbuffer_key].capacity;
    }
    if (info.has_forward_opaque) {
      ++forward_opaque_map[info.forward_key].capacity;
    }
    if (info.has_shadow) {
      ++shadow_map[info.shadow_key].capacity;
    }
    if (info.forward_blend) {
      forward_blend_items.push_back(i);
    }
  }

  // Camera region buckets: GBuffer batches, forward opaque batches, then
  // depth-sorted transparent segments (adjacent same-pipeline runs merge).
  for (const auto &[key, build] : gbuffer_map) {
    Bucket &bucket = buckets_.emplace_back();
    bucket.pass = BucketPass::kGBuffer;
    bucket.key = key;
    bucket.capacity = build.capacity;
  }
  for (const auto &[key, build] : forward_opaque_map) {
    Bucket &bucket = buckets_.emplace_back();
    bucket.pass = BucketPass::kForward;
    bucket.key = key;
    bucket.capacity = build.capacity;
  }
  // Assign stable indices to sorted buckets via lookups below.
  std::map<BucketKey, std::uint32_t, BucketKeyLess> gbuffer_ids;
  std::map<BucketKey, std::uint32_t, BucketKeyLess> forward_opaque_ids;
  std::map<BucketKey, std::uint32_t, BucketKeyLess> shadow_ids;
  for (std::uint32_t b = 0; b < buckets_.size(); ++b) {
    const BucketPass pass = buckets_[b].pass;
    const auto index = buckets_[b].key;
    if (pass == BucketPass::kGBuffer) {
      gbuffer_ids[index] = b;
    } else {
      forward_opaque_ids[index] = b;
    }
  }

  if (!forward_blend_items.empty()) {
    std::stable_sort(forward_blend_items.begin(), forward_blend_items.end(),
                     [this](std::uint32_t a, std::uint32_t b) {
                       return items_[a].sort_depth < items_[b].sort_depth;
                     });
    std::uint32_t begin = 0;
    while (begin < forward_blend_items.size()) {
      const BucketKey &key = temp[forward_blend_items[begin]].forward_key;
      std::uint32_t end = begin + 1;
      while (end < forward_blend_items.size()
             && temp[forward_blend_items[end]].forward_key == key) {
        ++end;
      }
      Bucket &bucket = buckets_.emplace_back();
      bucket.pass = BucketPass::kForward;
      bucket.key = key;
      bucket.capacity = end - begin;
      bucket.fixed = true;
      const std::uint32_t bucket_index = static_cast<std::uint32_t>(buckets_.size() - 1);
      for (std::uint32_t k = begin; k < end; ++k) {
        const std::uint32_t item_index = forward_blend_items[k];
        items_[item_index].bucket_ids[kBucketIndexForward] = bucket_index;
        items_[item_index].local_index = k - begin;
        items_[item_index].transparent_index = k;
      }
      begin = end;
    }
  }

  const std::uint32_t camera_bucket_count = static_cast<std::uint32_t>(buckets_.size());

  for (const auto &[key, build] : shadow_map) {
    Bucket &bucket = buckets_.emplace_back();
    bucket.pass = BucketPass::kShadow;
    bucket.key = key;
    bucket.capacity = build.capacity;
  }
  const std::uint32_t shadow_bucket_count =
      static_cast<std::uint32_t>(buckets_.size()) - camera_bucket_count;
  for (std::uint32_t i = 0; i < shadow_bucket_count; ++i) {
    shadow_ids[buckets_[camera_bucket_count + i].key] = camera_bucket_count + i;
  }

  // Fill per-item bucket IDs for compacted (non-transparent) buckets.
  for (std::uint32_t i = 0; i < items_.size(); ++i) {
    if (!items_[i].active) {
      continue;
    }
    const TempItemInfo &info = temp[i];
    if (info.has_gbuffer) {
      items_[i].bucket_ids[kBucketIndexGBuffer] = gbuffer_ids[info.gbuffer_key];
    }
    if (info.has_forward_opaque) {
      items_[i].bucket_ids[kBucketIndexForward] = forward_opaque_ids[info.forward_key];
    }
    if (info.has_shadow) {
      items_[i].bucket_ids[kBucketIndexShadow] = shadow_ids[info.shadow_key];
    }
  }

  // Prefix-sum command/count offsets per pass region.
  std::uint32_t camera_arg_total = 0;
  for (std::uint32_t b = 0; b < camera_bucket_count; ++b) {
    Bucket &bucket = buckets_[b];
    bucket.arg_offset = camera_arg_total;
    camera_arg_total += bucket.capacity;
    bucket.count_index = b;
  }
  std::uint32_t shadow_arg_total = 0;
  for (std::uint32_t i = 0; i < shadow_bucket_count; ++i) {
    Bucket &bucket = buckets_[camera_bucket_count + i];
    bucket.arg_offset = shadow_arg_total;
    shadow_arg_total += bucket.capacity;
    bucket.count_index = i;
  }

  header_.bucket_count = static_cast<std::uint32_t>(buckets_.size());
  header_.camera_bucket_count = camera_bucket_count;
  header_.shadow_arg_base = camera_arg_total;
  header_.shadow_arg_stride = shadow_arg_total;
  header_.shadow_count_base = camera_bucket_count;
  header_.shadow_count_stride = shadow_bucket_count;
  header_.stats_base = camera_bucket_count + 3U * shadow_bucket_count;

  total_command_capacity_ = camera_arg_total + kShadowCascadeCount * shadow_arg_total;
  total_count_capacity_ = header_.stats_base + FrameResources::kCountEntryCount;

  gpu_buckets_.resize(buckets_.size());
  for (std::uint32_t b = 0; b < buckets_.size(); ++b) {
    const Bucket &bucket = buckets_[b];
    gpu_buckets_[b] = GpuBucketEntry{
        .arg_offset = bucket.arg_offset,
        .count_index = bucket.count_index,
        .capacity = bucket.capacity,
        .flags = bucket.fixed ? kGpuBucketFlagFixed : 0U,
    };
  }
}

auto DrawList::WriteBuckets(FrameResources &resources, std::uint32_t slot) const -> bool {
  return resources.WriteBucketTable(slot, header_, std::span<const GpuBucketEntry>(gpu_buckets_));
}

auto DrawList::Write(RenderWorld &render_world, std::uint32_t slot) -> bool {
  instance_scratch_.resize(items_.size());
  cull_item_scratch_.resize(items_.size());
  for (std::uint32_t i = 0; i < items_.size(); ++i) {
    const DrawItem &item = items_[i];
    instance_scratch_[i] = item.instance;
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
        .gbuffer_bucket = item.bucket_ids[kBucketIndexGBuffer],
        .forward_bucket = item.bucket_ids[kBucketIndexForward],
        .shadow_bucket = item.bucket_ids[kBucketIndexShadow],
        .local_index = item.local_index,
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
