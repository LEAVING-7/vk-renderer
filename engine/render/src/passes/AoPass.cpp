#include "render/passes/AoPass.hpp"

#include <array>

#include "ao_frag_spv.h"
#include "core/Log.hpp"
#include "fullscreen_vert_spv.h"
#include "gpu/GpuCommon.hpp"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto AoPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  const std::array<VkFormat, 1> formats = {VK_FORMAT_R8_UNORM};
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(fullscreen_vert_spv),
                                   std::span(ao_frag_spv))
          .ColorFormats(formats)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create AO pipeline");
    return false;
  }
  return true;
}

void AoPass::Shutdown() { pipeline_.Reset(); }

void AoPass::Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
                    const FrameResources &resources, const BindlessResources &bindless,
                    std::uint32_t slot) {
  vkw::DescriptorWriter writer;
  writer.SampledImage(1, targets.GBufferView(1)).SampledImage(4, targets.DepthView());
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(targets.AoView(), vkw::ClearColor(1.0F, 1.0F, 1.0F, 1.0F)),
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
