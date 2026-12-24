#pragma once

#include "gpu/BindlessResources.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderTargets.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Screen-space ambient occlusion pass: reconstructs view positions from the
// GBuffer depth + normal and writes R8 occlusion used by lighting/forward.
class AoPass final {
 public:
  AoPass() = default;
  AoPass(const AoPass &) = delete;
  auto operator=(const AoPass &) -> AoPass & = delete;
  ~AoPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
              const FrameResources &resources, const BindlessResources &bindless,
              std::uint32_t slot);

 private:
  vkw::GraphicsPipeline pipeline_;
};

}  // namespace vkr
