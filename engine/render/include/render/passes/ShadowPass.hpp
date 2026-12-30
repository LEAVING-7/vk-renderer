#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>

#include "gpu/BindlessResources.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/Material.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderWorld.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"

#include <volk.h>

#include <glm/glm.hpp>

namespace vkr {

// Cascaded directional shadow maps (3 array layers). Surface-only opaque
// materials share one depth-only default bucket/pipeline; masked, deforming
// or custom-shadow material types use their registered shadow variant lazily
// created per type. The result stays in GENERAL for the lighting/forward
// passes.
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
              const RenderWorld &render_world, std::uint32_t slot,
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
  auto EnsureShadowPipeline(const vkw::Device &device, const RenderWorld &render_world,
                            MaterialTypeId type) -> VkPipeline;

  vkw::Image image_;
  vkw::ImageView array_view_;
  std::array<vkw::ImageView, kCascadeCount> layer_views_;
  vkw::Sampler sampler_;
  vkw::GraphicsPipeline pipeline_;
  std::unordered_map<MaterialTypeId, vkw::GraphicsPipeline> variant_pipelines_;
};

}  // namespace vkr
