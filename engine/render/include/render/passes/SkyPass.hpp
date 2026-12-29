#pragma once

#include "gpu/BindlessResources.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderTargets.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Independent sky pass: reconstructs the view ray and samples the sharp
// prefiltered environment cubemap as the visible studio background. Drawn
// after deferred lighting with a depth test that only accepts cleared depth
// (depth == 1) and preserves depth for transparent geometry.
class SkyPass final {
 public:
  SkyPass() = default;
  SkyPass(const SkyPass &) = delete;
  auto operator=(const SkyPass &) -> SkyPass & = delete;
  ~SkyPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
              const FrameResources &resources, const BindlessResources &bindless,
              std::uint32_t slot);

 private:
  vkw::GraphicsPipeline pipeline_;
};

}  // namespace vkr
