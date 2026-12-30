#include "render/passes/GBufferPass.hpp"

#include "asset/ModelData.hpp"
#include "core/Log.hpp"
#include "gbuffer_frag_spv.h"
#include "gbuffer_vert_spv.h"
#include "gpu/GpuCommon.hpp"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto GBufferPass::Init(const vkw::Device &device, const PassLayouts &layouts,
                       const std::array<VkFormat, 4> &formats) -> bool {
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
  auto builder = [&]() {
    return vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(gbuffer_vert_spv),
                                        std::span(gbuffer_frag_spv))
        .ColorFormats(formats)
        .DepthFormat(kDepthFormat)
        .VertexInput(bindings, attributes)
        .DepthTest(true)
        .DepthWrite(true)
        .FrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .DynamicState(VK_DYNAMIC_STATE_CULL_MODE)
        .DynamicState(VK_DYNAMIC_STATE_FRONT_FACE);
  };
  if (builder().CullMode(VK_CULL_MODE_BACK_BIT).Build(device, pipeline_) != VK_SUCCESS) {
    vkr::log::Error("failed to create GBuffer pipeline");
    return false;
  }
  wireframe_available_ = builder()
                             .CullMode(VK_CULL_MODE_NONE)
                             .PolygonMode(VK_POLYGON_MODE_LINE)
                             .Build(device, wireframe_pipeline_)
                         == VK_SUCCESS;
  return true;
}

void GBufferPass::Shutdown() {
  wireframe_pipeline_.Reset();
  pipeline_.Reset();
  wireframe_available_ = false;
}

void GBufferPass::Record(VkCommandBuffer cmd, const vkw::Device &device,
                         const RenderTargets &targets, const FrameResources &resources,
                         const BindlessResources &bindless, const DrawList &draw_list,
                         const RenderWorld &render_world, std::uint32_t slot,
                         FrameResources::IndirectSet camera_set, bool load_existing) {
  const VkAttachmentLoadOp color_load =
      load_existing ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
  const VkAttachmentLoadOp depth_load =
      load_existing ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
  const std::array<VkRenderingAttachmentInfo, 4> attachments = {
      vkw::MakeColorAttachment(targets.GBufferView(0), vkw::ClearColor(0.0F, 0.0F, 0.0F, 0.0F),
                               color_load),
      vkw::MakeColorAttachment(targets.GBufferView(1), vkw::ClearColor(0.0F, 0.0F, 0.0F, 0.0F),
                               color_load),
      vkw::MakeColorAttachment(targets.GBufferView(2), vkw::ClearColor(0.0F, 0.0F, 0.0F, 0.0F),
                               color_load),
      vkw::MakeColorAttachment(targets.GBufferView(3), vkw::ClearColor(0.0F, 0.0F, 0.0F, 0.0F),
                               color_load),
  };
  const VkRenderingAttachmentInfo depth_attachment = vkw::MakeDepthAttachment(
      targets.DepthView(), 1.0F, depth_load, VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL);
  vkw::CmdBeginRendering(device, cmd, targets.Extent(), attachments, &depth_attachment);
  vkw::CmdSetViewportScissor(device, cmd, targets.Extent());
  if (!render_world.Ready()) {
    vkw::CmdEndRendering(device, cmd);
    return;
  }
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 0,
                            resources.FrameSet(slot));
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 2,
                            bindless.Set());
  vkw::CmdBindVertexBuffer(device, cmd, 0, render_world.VertexBuffer().Handle(), 0);
  vkw::CmdBindIndexBuffer(device, cmd, render_world.IndexBuffer().Handle(), 0,
                          render_world.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);

  const auto draw_batch = [&](DrawCategory category, VkCullModeFlags cull, VkFrontFace face,
                              VkPipeline pipeline) {
    if (draw_list.CategoryCount(category) == 0) {
      return;
    }
    vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkw::CmdSetCullMode(device, cmd, cull);
    vkw::CmdSetFrontFace(device, cmd, face);
    const std::uint32_t arg_index = static_cast<std::uint32_t>(category);
    vkw::CmdDrawIndexedIndirectCount(
        device, cmd, resources.ArgBuffer(slot, camera_set).Handle(), resources.ArgOffset(arg_index),
        resources.CountBuffer(slot, camera_set).Handle(), resources.CountOffset(arg_index),
        resources.Capacity(), sizeof(VkDrawIndexedIndirectCommand));
  };
  draw_batch(DrawCategory::kOpaque, VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_COUNTER_CLOCKWISE,
             pipeline_.Handle());
  draw_batch(DrawCategory::kDoubleSided, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE,
             pipeline_.Handle());
  draw_batch(DrawCategory::kMirrored, VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_CLOCKWISE,
             pipeline_.Handle());
  if (wireframe_available_ && draw_list.CategoryCount(DrawCategory::kWireframe) > 0) {
    draw_batch(DrawCategory::kWireframe, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE,
               wireframe_pipeline_.Handle());
  }
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
