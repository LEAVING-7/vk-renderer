#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>

#include "gpu/BindlessResources.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/Material.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderTargets.hpp"
#include "render/RenderWorld.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Deferred GBuffer pass: writes compact RT0..RT3 + depth. Pipelines are keyed
// by material type (lazily created when a type first appears) and always use
// dynamic cull/front-face so double-sided and mirrored buckets share them.
// Wireframe selects a polygon-line pipeline at record time.
class GBufferPass final {
 public:
  GBufferPass() = default;
  GBufferPass(const GBufferPass &) = delete;
  auto operator=(const GBufferPass &) -> GBufferPass & = delete;
  ~GBufferPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts,
            const std::array<VkFormat, 4> &formats) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
              const FrameResources &resources, const BindlessResources &bindless,
              const DrawList &draw_list, const RenderWorld &render_world, std::uint32_t slot,
              FrameResources::IndirectSet camera_set, bool load_existing, bool wireframe);

  [[nodiscard]]
  auto WireframeAvailable() const -> bool {
    return wireframe_available_;
  }

 private:
  auto EnsurePipeline(const vkw::Device &device, const RenderWorld &render_world,
                      MaterialTypeId type, bool wireframe) -> VkPipeline;

  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  std::array<VkFormat, 4> formats_{};
  vkw::GraphicsPipeline pbr_pipeline_;
  vkw::GraphicsPipeline pbr_wireframe_pipeline_;
  std::unordered_map<std::uint64_t, vkw::GraphicsPipeline> type_pipelines_;
  bool wireframe_available_ = false;
};

}  // namespace vkr
