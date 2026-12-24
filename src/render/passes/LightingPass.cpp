#include "render/passes/LightingPass.hpp"

#include <array>

#include "core/GpuCommon.hpp"
#include "core/Log.hpp"
#include "fullscreen_vert_spv.h"
#include "lighting_frag_spv.h"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto LightingPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  const std::array<VkFormat, 1> formats = {kHdrFormat};
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(fullscreen_vert_spv),
                                   std::span(lighting_frag_spv))
          .ColorFormats(formats)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create lighting pipeline");
    return false;
  }
  return true;
}

void LightingPass::Shutdown() { pipeline_.Reset(); }

void LightingPass::Record(VkCommandBuffer cmd, const vkw::Device &device,
                          const RenderTargets &targets, const FrameResources &resources,
                          const BindlessResources &bindless, VkImageView shadow_view,
                          VkSampler shadow_sampler, VkImageView ao_view, std::uint32_t slot) {
  const std::array<VkDescriptorImageInfo, 5> sampled_infos = {{
      {.imageView = targets.GBufferView(0), .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
      {.imageView = targets.GBufferView(1), .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
      {.imageView = targets.GBufferView(2), .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
      {.imageView = targets.GBufferView(3), .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
      {.imageView = targets.DepthView(), .imageLayout = VK_IMAGE_LAYOUT_GENERAL},
  }};
  const VkDescriptorImageInfo shadow_info{
      .sampler = shadow_sampler,
      .imageView = shadow_view,
      .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
  };
  const VkDescriptorImageInfo ao_info{.imageView = ao_view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  std::array<VkWriteDescriptorSet, 7> writes{};
  for (std::uint32_t binding = 0; binding < 5; ++binding) {
    writes[binding] = VkWriteDescriptorSet{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstBinding = binding,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
        .pImageInfo = &sampled_infos[binding],
    };
  }
  writes[5] = VkWriteDescriptorSet{
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstBinding = 5,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .pImageInfo = &shadow_info,
  };
  writes[6] = VkWriteDescriptorSet{
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstBinding = 7,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
      .pImageInfo = &ao_info,
  };

  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(targets.HdrView(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F)),
  };
  vkw::CmdBeginRendering(device, cmd, targets.Extent(), attachments);
  vkw::CmdSetViewportScissor(device, cmd, targets.Extent());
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
