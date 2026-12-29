#pragma once

#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderTargets.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// HDR bloom: soft-knee bright pass from the half-resolution HDR target, a
// 13-tap downsample chain over 5 mips, and an additive 9-tap tent upsample
// chain back to mip 0. The final mip 0 is sampled by TonemapPass.
class BloomPass final {
 public:
  BloomPass() = default;
  BloomPass(const BloomPass &) = delete;
  auto operator=(const BloomPass &) -> BloomPass & = delete;
  ~BloomPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
              const FrameResources &resources, VkSampler sampler, VkImageView source_view,
              std::uint32_t slot);

 private:
  void RecordPass(VkCommandBuffer cmd, const vkw::Device &device,
                  const vkw::GraphicsPipeline &pipeline, const FrameResources &resources,
                  std::uint32_t slot, VkImageView source_view, VkSampler sampler,
                  VkImageView target_view, VkExtent2D extent, bool load_existing) const;

  vkw::GraphicsPipeline prefilter_pipeline_;
  vkw::GraphicsPipeline downsample_pipeline_;
  vkw::GraphicsPipeline upsample_pipeline_;
};

}  // namespace vkr
