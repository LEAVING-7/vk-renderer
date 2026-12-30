#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "gpu/GpuCommon.hpp"
#include "render/FrameResources.hpp"
#include "render/Material.hpp"
#include "render/RenderTypes.hpp"
#include "render/RenderWorld.hpp"
#include "render/ShaderLayout.hpp"

#include <glm/glm.hpp>

namespace vkr {

enum class BucketPass : std::uint8_t {
  kGBuffer = 0,
  kShadow = 1,
  kForward = 2,
};

enum class BucketCull : std::uint8_t {
  kBack = 0,
  kNone = 1,
};

// Bucket identity is the resolved per-pass pipeline configuration: material
// type, blend mode, cull mode and winding. Materials whose shadow variant is
// the shared depth-only default use kInvalidMaterialTypeId in the shadow key
// so they collapse into one default bucket.
struct BucketKey {
  MaterialTypeId material_type = kInvalidMaterialTypeId;
  BlendMode blend = BlendMode::kOpaque;
  BucketCull cull = BucketCull::kBack;
  bool mirrored = false;

  auto operator==(const BucketKey &) const -> bool = default;
};

struct BucketKeyLess {
  auto operator()(const BucketKey &a, const BucketKey &b) const -> bool {
    if (a.material_type != b.material_type) {
      return a.material_type < b.material_type;
    }
    if (a.blend != b.blend) {
      return static_cast<std::uint8_t>(a.blend) < static_cast<std::uint8_t>(b.blend);
    }
    if (a.cull != b.cull) {
      return static_cast<std::uint8_t>(a.cull) < static_cast<std::uint8_t>(b.cull);
    }
    return a.mirrored < b.mirrored;
  }
};

enum : std::uint32_t {
  kBucketIndexGBuffer = 0,
  kBucketIndexShadow = 1,
  kBucketIndexForward = 2,
};

struct Bucket {
  BucketPass pass = BucketPass::kGBuffer;
  BucketKey key{};
  std::uint32_t capacity = 0;
  // Command/count indexing relative to the bucket's pass region (camera for
  // GBuffer/Forward, one shadow cascade for Shadow).
  std::uint32_t arg_offset = 0;
  std::uint32_t count_index = 0;
  bool fixed = false;  // transparent segment: fixed slots, count = capacity
};

struct DrawItem {
  std::uint32_t first_index = 0;
  std::uint32_t index_count = 0;
  std::int32_t vertex_offset = 0;
  std::array<std::uint32_t, 3> bucket_ids{kNoBucket, kNoBucket, kNoBucket};
  std::uint32_t local_index = 0;
  InstanceData instance{};
  glm::vec4 center_radius{};  // world-space bounding sphere used by GPU culling
  glm::vec4 bounds_min{};     // world-space AABB for Hi-Z screen/depth bounds
  glm::vec4 bounds_max{};
  bool has_bounds = false;
  bool excluded_from_fit = false;
  bool active = false;
  float sort_depth = 0.0F;              // view-space z (more negative = farther)
  std::uint32_t transparent_index = 0;  // position in back-to-front order
  InstanceHandle instance_handle{};
};

// Stable per-object draw list: render-world instances own persistent object
// slots (one per primitive); holes stay inactive so GPU object IDs stay stable
// across frames. Frustum/Hi-Z culling happens on the GPU from uploaded cull
// items; this class writes instance data and cull metadata into the persistent
// RenderWorld object buffers, and builds the per-frame dynamic bucket table
// consumed by the culling shaders and draw passes.
class DrawList final {
 public:
  // wireframe no longer changes bucket classification: passes replace the
  // pipeline during recording instead (kept in the signature for callers).
  auto Build(const RenderWorld &render_world, const glm::mat4 &view_matrix,
             const RenderSettings &settings, bool wireframe_available) -> void;

  auto Write(RenderWorld &render_world, std::uint32_t slot) -> bool;
  auto WriteBuckets(FrameResources &resources, std::uint32_t slot) const -> bool;

  [[nodiscard]]
  auto ItemCount() const -> std::uint32_t {
    return static_cast<std::uint32_t>(items_.size());
  }

  [[nodiscard]]
  auto Items() const -> const std::vector<DrawItem> & {
    return items_;
  }

  [[nodiscard]]
  auto Buckets() const -> const std::vector<Bucket> & {
    return buckets_;
  }

  [[nodiscard]]
  auto Header() const -> const BucketTableHeader & {
    return header_;
  }

  [[nodiscard]]
  auto GpuBuckets() const -> const std::vector<GpuBucketEntry> & {
    return gpu_buckets_;
  }

  [[nodiscard]]
  auto TotalCommandCapacity() const -> std::uint32_t {
    return total_command_capacity_;
  }

  [[nodiscard]]
  auto TotalCountCapacity() const -> std::uint32_t {
    return total_count_capacity_;
  }

  [[nodiscard]]
  auto StatsBase() const -> std::uint32_t {
    return header_.stats_base;
  }

  [[nodiscard]]
  auto ShadowBucketCount() const -> std::uint32_t {
    return static_cast<std::uint32_t>(buckets_.size()) - header_.camera_bucket_count;
  }

  [[nodiscard]]
  auto CameraArgIndex(const Bucket &bucket) const -> std::uint32_t {
    return bucket.arg_offset;
  }

  [[nodiscard]]
  auto CameraCountIndex(const Bucket &bucket) const -> std::uint32_t {
    return bucket.count_index;
  }

  [[nodiscard]]
  auto ShadowArgIndex(std::uint32_t cascade, const Bucket &bucket) const -> std::uint32_t {
    return header_.shadow_arg_base + cascade * header_.shadow_arg_stride + bucket.arg_offset;
  }

  [[nodiscard]]
  auto ShadowCountIndex(std::uint32_t cascade, const Bucket &bucket) const -> std::uint32_t {
    return header_.shadow_count_base + cascade * header_.shadow_count_stride + bucket.count_index;
  }

 private:
  std::vector<DrawItem> items_;
  std::vector<Bucket> buckets_;
  std::vector<GpuBucketEntry> gpu_buckets_;
  BucketTableHeader header_{};
  std::uint32_t total_command_capacity_ = 0;
  std::uint32_t total_count_capacity_ = 0;
  std::vector<InstanceData> instance_scratch_;
  std::vector<CullItem> cull_item_scratch_;
};

}  // namespace vkr
