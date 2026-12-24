#pragma once

#include <array>

#include "gpu/BindlessResources.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderScene.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"

#include <volk.h>

#include <glm/glm.hpp>

namespace vkr {

// Cascaded directional shadow maps (3 array layers). Each cascade is rendered
// with the shared indirect instance path and a per-cascade light matrix push
// constant; the result stays in GENERAL for the lighting/forward passes.
class ShadowPass final {
 public:
  static constexpr std::uint32_t kCascadeCount = 3;

  ShadowPass() = default;
  ShadowPass(const ShadowPass &) = delete;
  auto operator=(const ShadowPass &) -> ShadowPass & = delete;
  ~ShadowPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts, vkw::Allocator &allocator,
            vkw::Uploader &uploader) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const FrameResources &resources,
              const BindlessResources &bindless, const DrawList &draw_list,
              const RenderScene &render_scene, std::uint32_t slot,
              const std::array<glm::mat4, kCascadeCount> &light_view_proj);

  [[nodiscard]]
  auto ArrayView() const -> VkImageView {
    return array_view_.Handle();
  }

  [[nodiscard]]
  auto Sampler() const -> VkSampler {
    return sampler_.Handle();
  }

  [[nodiscard]]
  auto Image() const -> VkImage {
    return image_.Handle();
  }

 private:
  vkw::Image image_;
  vkw::ImageView array_view_;
  std::array<vkw::ImageView, kCascadeCount> layer_views_;
  vkw::Sampler sampler_;
  vkw::GraphicsPipeline pipeline_;
};

}  // namespace vkr
