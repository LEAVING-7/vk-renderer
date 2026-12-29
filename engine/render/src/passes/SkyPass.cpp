#include "render/passes/SkyPass.hpp"

#include <array>

#include "core/Log.hpp"
#include "gpu/GpuCommon.hpp"
#include "sky_frag_spv.h"
#include "sky_vert_spv.h"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto SkyPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  const std::array<VkFormat, 1> formats = {kHdrFormat};
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(sky_vert_spv),
                                   std::span(sky_frag_spv))
          .ColorFormats(formats)
          .DepthFormat(kDepthFormat)
          .DepthTest(true)
          .DepthWrite(false)
          .DepthCompareOp(VK_COMPARE_OP_LESS_OR_EQUAL)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create sky pipeline");
    return false;
  }
  return true;
}

void SkyPass::Shutdown() { pipeline_.Reset(); }

void SkyPass::Record(VkCommandBuffer cmd, const vkw::Device &device, const RenderTargets &targets,
                     const FrameResources &resources, const BindlessResources &bindless,
                     std::uint32_t slot) {
  if (!pipeline_) {
    return;
  }
  const VkRenderingAttachmentInfo color_attachment =
      vkw::MakeColorAttachment(targets.HdrView(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F),
                               VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                               VK_IMAGE_LAYOUT_GENERAL);
  const VkRenderingAttachmentInfo depth_attachment =
      vkw::MakeDepthAttachment(targets.DepthView(), 1.0F, VK_ATTACHMENT_LOAD_OP_LOAD,
                               VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL);
  vkw::CmdBeginRendering(device, cmd, targets.Extent(), std::span(&color_attachment, 1),
                         &depth_attachment);
  vkw::CmdSetViewportScissor(device, cmd, targets.Extent());
  vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Handle());
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 0,
                            resources.FrameSet(slot));
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 2,
                            bindless.Set());
  vkw::CmdDraw(device, cmd, 3, 1, 0, 0);
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
