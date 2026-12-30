#pragma once

#include <cstdint>

#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Builds the per-frame clustered local-light grid: one invocation per
// (tile, depth slice) cluster tests every active point/spot light sphere
// against the cluster's view-space AABB and writes the compact light list.
class LightClusterPass final {
 public:
  LightClusterPass() = default;
  LightClusterPass(const LightClusterPass &) = delete;
  auto operator=(const LightClusterPass &) -> LightClusterPass & = delete;
  ~LightClusterPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void Record(VkCommandBuffer cmd, const vkw::Device &device, const FrameResources &resources,
              std::uint32_t slot, std::uint32_t cluster_count) const;

 private:
  vkw::PipelineLayout layout_;
  vkw::ComputePipeline pipeline_;
};

}  // namespace vkr
