#pragma once

#include <cstdint>
#include <span>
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

// Forward pass (alpha-blended and forward-shaded opaque materials into HDR,
// testing GBuffer depth) plus the generic outline/highlight overlay for an
// instance handle list. Forward pipelines are created lazily per material
// type/blend mode and use dynamic cull/front-face state.
class TransparentPass final {
 public:
  TransparentPass() = default;
  TransparentPass(const TransparentPass &) = delete;
  auto operator=(const TransparentPass &) -> TransparentPass & = delete;
  ~TransparentPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
              const FrameResources &resources, const BindlessResources &bindless,
              const DrawList &draw_list, const RenderWorld &render_world, VkImageView shadow_view,
              VkSampler shadow_sampler, VkImageView ao_view,
              std::span<const InstanceHandle> outlines, std::uint32_t slot,
              FrameResources::IndirectSet camera_set);

 private:
  auto EnsurePipeline(const vkw::Device &device, const RenderWorld &render_world,
                      const Bucket &bucket) -> VkPipeline;

  VkPipelineLayout layout_ = VK_NULL_HANDLE;
  std::unordered_map<std::uint64_t, vkw::GraphicsPipeline> pipelines_;
  vkw::GraphicsPipeline highlight_pipeline_;
};

}  // namespace vkr
