#pragma once

#include "gpu/BindlessResources.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderTargets.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Fullscreen deferred lighting: compact GBuffer + depth + shadow cascades ->
// linear HDR. Material data is fully encoded in the compact GBuffer.
class LightingPass final {
 public:
  LightingPass() = default;
  LightingPass(const LightingPass &) = delete;
  auto operator=(const LightingPass &) -> LightingPass & = delete;
  ~LightingPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
              const FrameResources &resources, const BindlessResources &bindless,
              VkImageView shadow_view, VkSampler shadow_sampler, VkImageView ao_view,
              std::uint32_t slot);

 private:
  vkw::GraphicsPipeline pipeline_;
};

}  // namespace vkr
