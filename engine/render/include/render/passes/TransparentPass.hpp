#pragma once

#include <cstdint>
#include <span>

#include "gpu/BindlessResources.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderTargets.hpp"
#include "render/RenderWorld.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Forward transparent pass (alpha-blended into HDR, testing GBuffer depth)
// plus the generic outline/highlight overlay for an instance handle list.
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
  vkw::GraphicsPipeline transparent_pipeline_;
  vkw::GraphicsPipeline highlight_pipeline_;
};

}  // namespace vkr
