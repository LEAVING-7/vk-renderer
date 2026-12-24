#include "render/passes/HiZPass.hpp"

#include <algorithm>
#include <array>
#include <span>

#include "core/Log.hpp"
#include "hiz_downsample_comp_spv.h"
#include "vkw/Commands.hpp"

namespace vkr {

auto HiZPass::Init(const vkw::Device &device) -> bool {
  Shutdown();
  const std::array<VkDescriptorSetLayoutBinding, 2> bindings = {
      VkDescriptorSetLayoutBinding{
          .binding = 0,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      },
      VkDescriptorSetLayoutBinding{
          .binding = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      },
  };
  if (set_layout_.Init(device, bindings, VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create Hi-Z descriptor layout");
    Shutdown();
    return false;
  }
  const VkDescriptorSetLayout set_layout = set_layout_.Handle();
  if (layout_.Init(device, std::span(&set_layout, 1)) != VK_SUCCESS) {
    vkr::log::Error("failed to create Hi-Z pipeline layout");
    Shutdown();
    return false;
  }
  if (pipeline_.Init(device, layout_.Handle(), std::span(hiz_downsample_comp_spv)) != VK_SUCCESS) {
    vkr::log::Error("failed to create Hi-Z downsample compute pipeline");
    Shutdown();
    return false;
  }
  return true;
}

void HiZPass::Shutdown() {
  pipeline_.Reset();
  layout_.Reset();
  set_layout_.Reset();
}

void HiZPass::Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
                     VkExtent2D extent) {
  if (!targets.HiZAvailable() || !pipeline_) {
    return;
  }
  const std::uint32_t mip_count = targets.HiZMipCount();
  vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_.Handle());
  for (std::uint32_t mip = 0; mip < mip_count; ++mip) {
    const VkDescriptorImageInfo src_info{
        .imageView = mip == 0 ? targets.DepthView() : targets.HiZMipView(mip - 1),
        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
    };
    const VkDescriptorImageInfo dst_info{
        .imageView = targets.HiZMipView(mip),
        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
    };
    const std::array<VkWriteDescriptorSet, 2> writes = {{
        VkWriteDescriptorSet{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .pImageInfo = &src_info,
        },
        VkWriteDescriptorSet{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstBinding = 1,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .pImageInfo = &dst_info,
        },
    }};
    vkw::CmdPushDescriptors(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_.Handle(), 0,
                            std::span(writes.data(), writes.size()));
    const std::uint32_t width = std::max(1U, extent.width >> mip);
    const std::uint32_t height = std::max(1U, extent.height >> mip);
    vkw::CmdDispatch(device, cmd, (width + 7U) / 8U, (height + 7U) / 8U);
    if (mip + 1 < mip_count) {
      vkw::CmdImageBarrier(
          device, cmd, targets.HiZImage(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
          VK_IMAGE_LAYOUT_GENERAL, vkw::stage::kComputeShader, vkw::access::kShaderStorageWrite,
          vkw::stage::kComputeShader,
          vkw::access::kShaderSampledRead | vkw::access::kShaderStorageWrite, mip, 1);
    }
  }
}

}  // namespace vkr
