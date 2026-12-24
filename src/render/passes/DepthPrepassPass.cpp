#include "render/passes/DepthPrepassPass.hpp"

#include <array>

#include "asset/ModelData.hpp"
#include "core/GpuCommon.hpp"
#include "core/Log.hpp"
#include "depth_prepass_frag_spv.h"
#include "gbuffer_vert_spv.h"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto DepthPrepassPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  const std::array<VkVertexInputBindingDescription, 1> bindings = {
      VkVertexInputBindingDescription{.binding = 0,
                                      .stride = static_cast<std::uint32_t>(sizeof(Vertex)),
                                      .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
  };
  const std::array<VkVertexInputAttributeDescription, 4> attributes = {
      VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
      VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT,
                                        static_cast<std::uint32_t>(offsetof(Vertex, normal))},
      VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT,
                                        static_cast<std::uint32_t>(offsetof(Vertex, uv))},
      VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
                                        static_cast<std::uint32_t>(offsetof(Vertex, tangent))},
  };
  // Reuse the GBuffer vertex shader so gl_Position is bit-for-bit identical to
  // the later color pass that depth-tests against this prepass depth.
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(gbuffer_vert_spv),
                                   std::span(depth_prepass_frag_spv))
          .DepthFormat(kDepthFormat)
          .VertexInput(bindings, attributes)
          .DepthTest(true)
          .DepthWrite(true)
          .FrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
          .DynamicState(VK_DYNAMIC_STATE_CULL_MODE)
          .DynamicState(VK_DYNAMIC_STATE_FRONT_FACE)
          .CullMode(VK_CULL_MODE_BACK_BIT)
          .Build(device, pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create depth prepass pipeline");
    return false;
  }
  return true;
}

void DepthPrepassPass::Shutdown() { pipeline_.Reset(); }

void DepthPrepassPass::Record(VkCommandBuffer cmd, const vkw::Device &device,
                              const RenderTargets &targets, const FrameResources &resources,
                              const BindlessResources &bindless, const DrawList &draw_list,
                              const RenderScene &render_scene, std::uint32_t slot) {
  const VkRenderingAttachmentInfo depth_attachment =
      vkw::MakeDepthAttachment(targets.DepthView(), 1.0F, VK_ATTACHMENT_LOAD_OP_CLEAR,
                               VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL);
  vkw::CmdBeginRendering(device, cmd, targets.Extent(), {}, &depth_attachment);
  vkw::CmdSetViewportScissor(device, cmd, targets.Extent());
  if (!render_scene.Ready() || !static_cast<bool>(pipeline_)) {
    vkw::CmdEndRendering(device, cmd);
    return;
  }
  vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Handle());
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 0,
                            resources.FrameSet(slot));
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 2,
                            bindless.Set());
  vkw::CmdBindVertexBuffer(device, cmd, 0, render_scene.VertexBuffer().Handle(), 0);
  vkw::CmdBindIndexBuffer(device, cmd, render_scene.IndexBuffer().Handle(), 0,
                          render_scene.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);

  const auto draw_batch = [&](DrawCategory category, VkCullModeFlags cull, VkFrontFace face) {
    if (draw_list.CategoryCount(category) == 0) {
      return;
    }
    vkw::CmdSetCullMode(device, cmd, cull);
    vkw::CmdSetFrontFace(device, cmd, face);
    const std::uint32_t arg_index = static_cast<std::uint32_t>(category);
    device->vkCmdDrawIndexedIndirectCount(
        cmd, resources.ArgBuffer(slot, FrameResources::IndirectSet::kCull).Handle(),
        resources.ArgOffset(arg_index),
        resources.CountBuffer(slot, FrameResources::IndirectSet::kCull).Handle(),
        resources.CountOffset(arg_index), resources.Capacity(),
        sizeof(VkDrawIndexedIndirectCommand));
  };
  draw_batch(DrawCategory::kOpaque, VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_COUNTER_CLOCKWISE);
  draw_batch(DrawCategory::kDoubleSided, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE);
  draw_batch(DrawCategory::kMirrored, VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_CLOCKWISE);
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
