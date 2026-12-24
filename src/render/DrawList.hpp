#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "core/AppState.hpp"
#include "core/GpuCommon.hpp"
#include "core/MathUtil.hpp"
#include "render/FrameResources.hpp"
#include "render/RenderScene.hpp"
#include "render/ShaderLayout.hpp"
#include "scene/Scene.hpp"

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
  bool camera_visible = true;
  bool shadow_visible = true;
  float sort_depth = 0.0F;  // view-space z (more negative = farther)
};

// Builds the per-frame draw list from Scene + RenderScene: visibility
// classification, frustum culling, grouping by GL state category and
// back-to-front sorting of transparent items. Writes instance data and
// indirect arguments into the frame slot's buffers.
class DrawList final {
 public:
  static constexpr std::uint32_t kCategoryCount = static_cast<std::uint32_t>(DrawCategory::kCount);

  auto Build(const Scene &scene, const RenderScene &render_scene,
             const std::array<Frustum, kShadowCascadeCount> &shadow_frusta,
             const Frustum &camera_frustum, const glm::mat4 &view_matrix,
             const RenderSettings &settings, bool wireframe_available) -> void;

  auto Write(FrameResources &resources, std::uint32_t slot) -> bool;

  [[nodiscard]]
  auto CategoryBase(DrawCategory category) const -> std::uint32_t {
    return category_bases_[static_cast<std::uint32_t>(category)];
  }

  [[nodiscard]]
  auto CategoryCount(DrawCategory category) const -> std::uint32_t {
    return category_counts_[static_cast<std::uint32_t>(category)];
  }

  [[nodiscard]]
  auto VisibleCount(DrawCategory category) const -> std::uint32_t {
    return visible_counts_[static_cast<std::uint32_t>(category)];
  }

  [[nodiscard]]
  auto ShadowVisibleCount() const -> std::uint32_t {
    return shadow_visible_count_;
  }

  [[nodiscard]]
  auto Items() const -> const std::vector<DrawItem> & {
    return items_;
  }

  [[nodiscard]]
  auto CameraDrawCalls() const -> std::uint32_t {
    return camera_draw_calls_;
  }

  [[nodiscard]]
  auto VisibleTriangles() const -> std::uint32_t {
    return visible_triangles_;
  }

 private:
  std::vector<DrawItem> items_;
  std::array<std::uint32_t, kCategoryCount> category_bases_{};
  std::array<std::uint32_t, kCategoryCount> category_counts_{};
  std::array<std::uint32_t, kCategoryCount> visible_counts_{};
  std::uint32_t shadow_visible_count_ = 0;
  std::uint32_t camera_draw_calls_ = 0;
  std::uint32_t visible_triangles_ = 0;
  std::vector<InstanceData> instance_scratch_;
  std::vector<VkDrawIndexedIndirectCommand> arg_scratch_;
};

}  // namespace vkr
