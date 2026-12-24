#pragma once

#include <array>

#include "gpu/BindlessResources.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderScene.hpp"
#include "render/RenderTargets.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Deferred GBuffer pass: writes compact RT0..RT3 + depth. One fill pipeline
// with dynamic cull/front-face covers opaque, double-sided and mirrored
// batches; an optional polygon-line pipeline handles wireframe mode.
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
              const DrawList &draw_list, const RenderScene &render_scene, std::uint32_t slot,
              FrameResources::IndirectSet camera_set, bool depth_preloaded);

  [[nodiscard]]
  auto WireframeAvailable() const -> bool {
    return wireframe_available_;
  }

 private:
  vkw::GraphicsPipeline pipeline_;
  vkw::GraphicsPipeline prepass_pipeline_;
  vkw::GraphicsPipeline wireframe_pipeline_;
  bool wireframe_available_ = false;
};

}  // namespace vkr
