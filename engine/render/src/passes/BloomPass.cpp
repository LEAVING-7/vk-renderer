#include "render/passes/BloomPass.hpp"

#include <array>

#include "bloom_downsample_frag_spv.h"
#include "bloom_prefilter_frag_spv.h"
#include "bloom_upsample_frag_spv.h"
#include "core/Log.hpp"
#include "fullscreen_vert_spv.h"
#include "gpu/GpuCommon.hpp"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {
namespace {

void BloomImageBarrier(const vkw::Device &device, VkCommandBuffer cmd, VkImage image) {
  vkw::CmdImageBarrier(device, cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                       VK_IMAGE_LAYOUT_GENERAL, vkw::stage::kAllGraphics,
                       vkw::access::kMemoryRead | vkw::access::kMemoryWrite,
                       vkw::stage::kAllGraphics,
                       vkw::access::kMemoryRead | vkw::access::kMemoryWrite);
}

}  // namespace

auto BloomPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  const std::array<VkFormat, 1> formats = {kHdrFormat};
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(fullscreen_vert_spv),
                                   std::span(bloom_prefilter_frag_spv))
          .ColorFormats(formats)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, prefilter_pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create bloom prefilter pipeline");
    Shutdown();
    return false;
  }
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(fullscreen_vert_spv),
                                   std::span(bloom_downsample_frag_spv))
          .ColorFormats(formats)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, downsample_pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create bloom downsample pipeline");
    Shutdown();
    return false;
  }
  const VkPipelineColorBlendAttachmentState additive{
      .blendEnable = VK_TRUE,
      .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
      .dstColorBlendFactor = VK_BLEND_FACTOR_ONE,
      .colorBlendOp = VK_BLEND_OP_ADD,
      .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
      .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
      .alphaBlendOp = VK_BLEND_OP_ADD,
      .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                        | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
  };
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(fullscreen_vert_spv),
                                   std::span(bloom_upsample_frag_spv))
          .ColorFormats(formats)
          .CullMode(VK_CULL_MODE_NONE)
          .BlendAttachments(std::span(&additive, 1))
          .Build(device, upsample_pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create bloom upsample pipeline");
    Shutdown();
    return false;
  }
  return true;
}

void BloomPass::Shutdown() {
  upsample_pipeline_.Reset();
  downsample_pipeline_.Reset();
  prefilter_pipeline_.Reset();
}

void BloomPass::RecordPass(VkCommandBuffer cmd, const vkw::Device &device,
                           const vkw::GraphicsPipeline &pipeline, const FrameResources &resources,
                           std::uint32_t slot, VkImageView source_view, VkSampler sampler,
                           VkImageView target_view, VkExtent2D extent,
                           bool load_existing) const {
  const VkDescriptorImageInfo source_info{
      .sampler = sampler,
      .imageView = source_view,
      .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
  };
  const VkWriteDescriptorSet write{
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstBinding = 9,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
      .pImageInfo = &source_info,
  };
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(target_view, vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F),
                               load_existing ? VK_ATTACHMENT_LOAD_OP_LOAD
                                             : VK_ATTACHMENT_LOAD_OP_CLEAR,
                               VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL),
  };
  vkw::CmdBeginRendering(device, cmd, extent, attachments);
  vkw::CmdSetViewportScissor(device, cmd, extent);
  vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Handle());
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout(), 0,
                            resources.FrameSet(slot));
  vkw::CmdPushDescriptors(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout(), 1,
                          std::span(&write, 1));
  vkw::CmdDraw(device, cmd, 3, 1, 0, 0);
  vkw::CmdEndRendering(device, cmd);
}

void BloomPass::Record(VkCommandBuffer cmd, const vkw::Device &device,
                       const RenderTargets &targets, const FrameResources &resources,
                       VkSampler sampler, VkImageView source_view, std::uint32_t slot) {
  if (!prefilter_pipeline_ || !downsample_pipeline_ || !upsample_pipeline_
      || targets.BloomView(0) == VK_NULL_HANDLE) {
    return;
  }
  constexpr std::uint32_t kMips = RenderTargets::kBloomMipCount;

  RecordPass(cmd, device, prefilter_pipeline_, resources, slot, source_view, sampler,
             targets.BloomView(0), targets.BloomExtent(0), false);
  BloomImageBarrier(device, cmd, targets.BloomImage(0));
  for (std::uint32_t mip = 1; mip < kMips; ++mip) {
    RecordPass(cmd, device, downsample_pipeline_, resources, slot, targets.BloomView(mip - 1),
               sampler, targets.BloomView(mip), targets.BloomExtent(mip), false);
    BloomImageBarrier(device, cmd, targets.BloomImage(mip));
  }
  for (std::uint32_t mip = kMips - 1; mip > 0; --mip) {
    const std::uint32_t dst = mip - 1;
    BloomImageBarrier(device, cmd, targets.BloomImage(dst));
    RecordPass(cmd, device, upsample_pipeline_, resources, slot, targets.BloomView(mip), sampler,
               targets.BloomView(dst), targets.BloomExtent(dst), true);
    BloomImageBarrier(device, cmd, targets.BloomImage(dst));
  }
}

}  // namespace vkr
