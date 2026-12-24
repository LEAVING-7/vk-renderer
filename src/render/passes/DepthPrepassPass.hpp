#pragma once

#include "gpu/BindlessResources.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderScene.hpp"
#include "render/RenderTargets.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Depth-only prepass for Hi-Z occlusion culling: renders frustum-culled opaque
// categories into the scene depth buffer with alpha-mask discard, using the
// GPU-compacted indirect count args. The GBuffer pass then loads this depth
// with depth-write disabled and shades only the occlusion-visible draws.
class DepthPrepassPass final {
 public:
  DepthPrepassPass() = default;
  DepthPrepassPass(const DepthPrepassPass &) = delete;
  auto operator=(const DepthPrepassPass &) -> DepthPrepassPass & = delete;
  ~DepthPrepassPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
              const FrameResources &resources, const BindlessResources &bindless,
              const DrawList &draw_list, const RenderScene &render_scene, std::uint32_t slot);

 private:
  vkw::GraphicsPipeline pipeline_;
};

}  // namespace vkr
