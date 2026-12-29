#pragma once

#include "gpu/BindlessResources.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Temporal anti-aliasing resolve: reprojects last frame's history with the
// camera motion (unjittered view-projection), clips history to the current 3x3
// neighborhood (variance clipping) and blends it with the current HDR color.
// Alpha stores current linear depth; an edge-preserving depth test rejects
// disoccluded history in flat regions while still accumulating silhouette AA.
class TaaPass final {
 public:
  TaaPass() = default;
  TaaPass(const TaaPass &) = delete;
  auto operator=(const TaaPass &) -> TaaPass & = delete;
  ~TaaPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
              VkImageView hdr_view, VkImageView depth_view, VkImageView history_view,
              VkImageView output_view, VkSampler history_sampler,
              const FrameResources &resources, const BindlessResources &bindless,
              std::uint32_t slot);

 private:
  vkw::GraphicsPipeline pipeline_;
};

}  // namespace vkr
