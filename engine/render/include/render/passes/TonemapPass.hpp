#pragma once

#include "gpu/BindlessResources.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Converts linear HDR to the UNORM swapchain with ACES + linear->sRGB.
class TonemapPass final {
 public:
  TonemapPass() = default;
  TonemapPass(const TonemapPass &) = delete;
  auto operator=(const TonemapPass &) -> TonemapPass & = delete;
  ~TonemapPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts, VkFormat swapchain_format)
      -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
              VkImageView hdr_view, VkImageView bloom_view, VkSampler bloom_sampler,
              VkImageView shadow_view, VkImageView swapchain_view, const FrameResources &resources,
              const BindlessResources &bindless, std::uint32_t slot);

 private:
  vkw::GraphicsPipeline pipeline_;
};

}  // namespace vkr
