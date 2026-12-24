#pragma once

#include <cstdint>

#include "gpu/BindlessResources.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderScene.hpp"
#include "render/RenderTargets.hpp"
#include "scene/Scene.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Forward transparent pass (alpha-blended into HDR, testing GBuffer depth)
// plus the selected-node orange wireframe highlight overlay.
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
              const DrawList &draw_list, const Scene &scene, const RenderScene &render_scene,
              VkImageView shadow_view, VkSampler shadow_sampler, VkImageView ao_view,
              std::int32_t selected_node, std::uint32_t slot,
              FrameResources::IndirectSet camera_set);

 private:
  vkw::GraphicsPipeline transparent_pipeline_;
  vkw::GraphicsPipeline highlight_pipeline_;
};

}  // namespace vkr
