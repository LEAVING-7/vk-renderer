#include "render/passes/LightingPass.hpp"

#include <array>

#include "core/Log.hpp"
#include "fullscreen_vert_spv.h"
#include "gpu/GpuCommon.hpp"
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
  vkw::DescriptorWriter writer;
  for (std::uint32_t binding = 0; binding < 4; ++binding) {
    writer.SampledImage(binding, targets.GBufferView(binding));
  }
  writer.SampledImage(4, targets.DepthView())
      .CombinedImageSampler(5, shadow_view, shadow_sampler)
      .SampledImage(7, ao_view);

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
  writer.Push(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 1);
  vkw::CmdDraw(device, cmd, 3, 1, 0, 0);
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
