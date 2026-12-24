#pragma once

#include <cstdint>

#include "render/RenderTargets.hpp"
#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

#include <volk.h>

namespace vkr {

// Builds the max-depth Hi-Z pyramid (R32_SFLOAT mip chain) from the scene
// depth buffer using a compute mip reduction. The depth image and Hi-Z image
// are both in VK_IMAGE_LAYOUT_GENERAL; callers insert the surrounding
// depth-write -> compute-read and final compute-write -> occlusion-read
// barriers. Per-mip dependencies between dispatches are inserted here.
class HiZPass final {
 public:
  HiZPass() = default;
  HiZPass(const HiZPass &) = delete;
  auto operator=(const HiZPass &) -> HiZPass & = delete;
  ~HiZPass() = default;

  auto Init(const vkw::Device &device) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
              VkExtent2D extent);

  [[nodiscard]]
  auto Available() const -> bool {
    return static_cast<bool>(pipeline_);
  }

 private:
  vkw::DescriptorSetLayout set_layout_;
  vkw::PipelineLayout layout_;
  vkw::ComputePipeline pipeline_;
};

}  // namespace vkr
