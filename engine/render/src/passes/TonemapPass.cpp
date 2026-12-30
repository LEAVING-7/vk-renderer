#include "render/passes/TonemapPass.hpp"

#include <array>

#include "core/Log.hpp"
#include "fullscreen_vert_spv.h"
#include "tonemap_frag_spv.h"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto TonemapPass::Init(const vkw::Device &device, const PassLayouts &layouts,
                       VkFormat swapchain_format) -> bool {
  Shutdown();
  const std::array<VkFormat, 1> formats = {swapchain_format};
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(fullscreen_vert_spv),
                                   std::span(tonemap_frag_spv))
          .ColorFormats(formats)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create tonemap pipeline");
    return false;
  }
  return true;
}

void TonemapPass::Shutdown() { pipeline_.Reset(); }

void TonemapPass::Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
                         VkImageView hdr_view, VkImageView bloom_view, VkSampler bloom_sampler,
                         VkImageView shadow_view, VkImageView swapchain_view,
                         const FrameResources &resources, const BindlessResources &bindless,
                         std::uint32_t slot) {
  const VkDescriptorImageInfo hdr_info{.imageView = hdr_view,
                                       .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkDescriptorImageInfo bloom_info{
      .sampler = bloom_sampler,
      .imageView = bloom_view,
      .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
  };
  const VkDescriptorImageInfo shadow_info{
      .imageView = shadow_view,
      .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
  };
  const std::array<VkWriteDescriptorSet, 3> writes = {{
      VkWriteDescriptorSet{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstBinding = 6,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .pImageInfo = &hdr_info,
      },
      VkWriteDescriptorSet{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstBinding = 9,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .pImageInfo = &bloom_info,
      },
      VkWriteDescriptorSet{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstBinding = 11,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
          .pImageInfo = &shadow_info,
      },
  }};
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(swapchain_view, vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F)),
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
