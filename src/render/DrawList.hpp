#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "core/AppState.hpp"
#include "core/GpuCommon.hpp"
#include "render/FrameResources.hpp"
#include "render/RenderScene.hpp"
#include "render/ShaderLayout.hpp"
#include "scene/Scene.hpp"

#include <glm/glm.hpp>

namespace vkr {

enum class DrawCategory : std::uint32_t {
  kOpaque = 0,
  kDoubleSided,
  kMirrored,
  kWireframe,
  kTransparent,
  kCount,
};

struct DrawItem {
  std::uint32_t first_index = 0;
  std::uint32_t index_count = 0;
  DrawCategory category = DrawCategory::kOpaque;
  InstanceData instance{};
  glm::vec4 center_radius{};  // world-space bounding sphere used by GPU culling
  glm::vec4 bounds_min{};     // world-space AABB for Hi-Z screen/depth bounds
  glm::vec4 bounds_max{};
  bool has_bounds = false;
  bool active = true;
  float sort_depth = 0.0F;              // view-space z (more negative = farther)
  std::uint32_t transparent_index = 0;  // position in back-to-front order
};

// Stable per-object draw list: one entry per scene node primitive in a fixed
// traversal order (inactive/hidden nodes are kept with the inactive flag so
// GPU object IDs stay stable across frames and visibility state survives
// reordering). Frustum/Hi-Z culling happens on the GPU from the uploaded cull
// items; this class writes instance data and cull metadata into the persistent
// scene object buffers.
class DrawList final {
 public:
  static constexpr std::uint32_t kCategoryCount = static_cast<std::uint32_t>(DrawCategory::kCount);

  auto Build(const Scene &scene, const RenderScene &render_scene, const glm::mat4 &view_matrix,
             const RenderSettings &settings, bool wireframe_available) -> void;

  auto Write(RenderScene &render_scene, std::uint32_t slot) -> bool;

  [[nodiscard]]
  auto CategoryCount(DrawCategory category) const -> std::uint32_t {
    return category_counts_[static_cast<std::uint32_t>(category)];
  }

  [[nodiscard]]
  auto ItemCount() const -> std::uint32_t {
    return static_cast<std::uint32_t>(items_.size());
  }

  [[nodiscard]]
  auto TransparentCount() const -> std::uint32_t {
    return CategoryCount(DrawCategory::kTransparent);
  }

  [[nodiscard]]
  auto Items() const -> const std::vector<DrawItem> & {
    return items_;
  }

 private:
  std::vector<DrawItem> items_;
  std::array<std::uint32_t, kCategoryCount> category_counts_{};
  std::vector<InstanceData> instance_scratch_;
  std::vector<CullItem> cull_item_scratch_;
};

}  // namespace vkr
