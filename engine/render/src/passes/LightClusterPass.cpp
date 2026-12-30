#include "render/passes/LightClusterPass.hpp"

#include <span>

#include "cluster_build_comp_spv.h"
#include "core/Log.hpp"
#include "vkw/Commands.hpp"

namespace vkr {

auto LightClusterPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  const VkDescriptorSetLayout frame_layout = layouts.FrameLayout().Handle();
  if (layout_.Init(device, std::span(&frame_layout, 1)) != VK_SUCCESS) {
    vkr::log::Error("failed to create light cluster pipeline layout");
    Shutdown();
    return false;
  }
  if (pipeline_.Init(device, layout_.Handle(), std::span(cluster_build_comp_spv)) != VK_SUCCESS) {
    vkr::log::Error("failed to create light cluster compute pipeline");
    Shutdown();
    return false;
  }
  return true;
}

void LightClusterPass::Shutdown() {
  pipeline_.Reset();
  layout_.Reset();
}

void LightClusterPass::Record(VkCommandBuffer cmd, const vkw::Device &device,
                              const FrameResources &resources, std::uint32_t slot,
                              std::uint32_t cluster_count) const {
  if (!pipeline_ || cluster_count == 0) {
    return;
  }
  vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_.Handle());
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_.Layout(), 0,
                            resources.FrameSet(slot));
  constexpr std::uint32_t kGroupSize = 64;
  vkw::CmdDispatch(device, cmd, (cluster_count + kGroupSize - 1U) / kGroupSize);
}

}  // namespace vkr
