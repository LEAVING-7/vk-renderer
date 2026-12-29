#include "render/passes/TaaPass.hpp"

#include <array>

#include "core/Log.hpp"
#include "fullscreen_vert_spv.h"
#include "gpu/GpuCommon.hpp"
#include "taa_frag_spv.h"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto TaaPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  const std::array<VkFormat, 1> formats = {kHdrFormat};
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(fullscreen_vert_spv),
                                   std::span(taa_frag_spv))
          .ColorFormats(formats)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create TAA pipeline");
    return false;
  }
  return true;
}

void TaaPass::Shutdown() { pipeline_.Reset(); }

void TaaPass::Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
                     VkImageView hdr_view, VkImageView depth_view, VkImageView history_view,
                     VkImageView output_view, VkSampler history_sampler,
                     const FrameResources &resources, const BindlessResources &bindless,
                     std::uint32_t slot) {
  const VkDescriptorImageInfo depth_info{.imageView = depth_view,
                                         .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkDescriptorImageInfo hdr_info{.imageView = hdr_view,
                                       .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkDescriptorImageInfo history_info{
      .sampler = history_sampler,
      .imageView = history_view,
      .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
  };
  const std::array<VkWriteDescriptorSet, 3> writes = {{
      VkWriteDescriptorSet{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstBinding = 4,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .pImageInfo = &depth_info,
      },
      VkWriteDescriptorSet{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstBinding = 6,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .pImageInfo = &hdr_info,
      },
      VkWriteDescriptorSet{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstBinding = 10,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .pImageInfo = &history_info,
      },
  }};
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(output_view, vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F)),
  };
  vkw::CmdBeginRendering(device, cmd, extent, attachments);
  vkw::CmdSetViewportScissor(device, cmd, extent);
  vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Handle());
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 0,
                            resources.FrameSet(slot));
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 2,
                            bindless.Set());
  vkw::CmdPushDescriptors(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 1,
                          std::span(writes.data(), writes.size()));
  vkw::CmdDraw(device, cmd, 3, 1, 0, 0);
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
