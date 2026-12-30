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
  layout_ = layouts.Layout().Handle();
  formats_ = formats;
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
    return vkw::GraphicsPipelineBuilder(layout_, std::span(gbuffer_vert_spv),
                                        std::span(gbuffer_frag_spv))
        .ColorFormats(formats_)
        .DepthFormat(kDepthFormat)
        .VertexInput(bindings, attributes)
        .DepthTest(true)
        .DepthWrite(true)
        .FrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .DynamicState(VK_DYNAMIC_STATE_CULL_MODE)
        .DynamicState(VK_DYNAMIC_STATE_FRONT_FACE);
  };
  if (builder().CullMode(VK_CULL_MODE_BACK_BIT).Build(device, pbr_pipeline_) != VK_SUCCESS) {
    vkr::log::Error("failed to create GBuffer pipeline");
    return false;
  }
  wireframe_available_ = builder()
                             .CullMode(VK_CULL_MODE_NONE)
                             .PolygonMode(VK_POLYGON_MODE_LINE)
                             .Build(device, pbr_wireframe_pipeline_)
                         == VK_SUCCESS;
  return true;
}

void GBufferPass::Shutdown() {
  type_pipelines_.clear();
  pbr_wireframe_pipeline_.Reset();
  pbr_pipeline_.Reset();
  layout_ = VK_NULL_HANDLE;
  wireframe_available_ = false;
}

auto GBufferPass::EnsurePipeline(const vkw::Device &device, const RenderWorld &render_world,
                                 MaterialTypeId type, bool wireframe) -> VkPipeline {
  const MaterialRegistry &registry = render_world.MaterialTypes();
  if (type == render_world.PbrMaterialType()) {
    const VkPipeline handle = wireframe ? pbr_wireframe_pipeline_.Handle() : pbr_pipeline_.Handle();
    return handle;
  }
  const std::uint64_t key = (static_cast<std::uint64_t>(type) << 1U) | (wireframe ? 1U : 0U);
  if (const auto it = type_pipelines_.find(key); it != type_pipelines_.end()) {
    return it->second.Handle();
  }
  const MaterialTypeInfo *info = registry.Get(type);
  if (info == nullptr) {
    return VK_NULL_HANDLE;
  }
  const ShaderVariant &variant = info->variants[static_cast<std::size_t>(PassKind::kGBuffer)];
  if (!variant.Valid()) {
    return VK_NULL_HANDLE;
  }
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
  vkw::GraphicsPipeline pipeline;
  if (vkw::GraphicsPipelineBuilder(layout_, variant.vert, variant.frag)
          .ColorFormats(formats_)
          .DepthFormat(kDepthFormat)
          .VertexInput(bindings, attributes)
          .DepthTest(true)
          .DepthWrite(true)
          .CullMode(VK_CULL_MODE_BACK_BIT)
          .FrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
          .PolygonMode(wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL)
          .DynamicState(VK_DYNAMIC_STATE_CULL_MODE)
          .DynamicState(VK_DYNAMIC_STATE_FRONT_FACE)
          .Build(device, pipeline)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create GBuffer pipeline for material type '{}'", info->id_string);
    return VK_NULL_HANDLE;
  }
  VkPipeline handle = pipeline.Handle();
  type_pipelines_.emplace(key, std::move(pipeline));
  return handle;
}

void GBufferPass::Record(VkCommandBuffer cmd, const vkw::Device &device,
                         const RenderTargets &targets, const FrameResources &resources,
                         const BindlessResources &bindless, const DrawList &draw_list,
                         const RenderWorld &render_world, std::uint32_t slot,
                         FrameResources::IndirectSet camera_set, bool load_existing,
                         bool wireframe) {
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
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0,
                            resources.FrameSet(slot));
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 2,
                            bindless.Set());
  vkw::CmdBindVertexBuffer(device, cmd, 0, render_world.VertexBuffer().Handle(), 0);
  vkw::CmdBindIndexBuffer(device, cmd, render_world.IndexBuffer().Handle(), 0,
                          render_world.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);

  VkPipeline bound_pipeline = VK_NULL_HANDLE;
  for (const Bucket &bucket : draw_list.Buckets()) {
    if (bucket.pass != BucketPass::kGBuffer || bucket.capacity == 0) {
      continue;
    }
    const VkPipeline pipeline = EnsurePipeline(device, render_world, bucket.key.material_type,
                                               wireframe && wireframe_available_);
    if (pipeline == VK_NULL_HANDLE) {
      continue;
    }
    if (pipeline != bound_pipeline) {
      vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      bound_pipeline = pipeline;
    }
    const bool effective_wireframe = wireframe && wireframe_available_;
    const VkCullModeFlags cull = (effective_wireframe || bucket.key.cull == BucketCull::kNone)
                                     ? VK_CULL_MODE_NONE
                                     : VK_CULL_MODE_BACK_BIT;
    const VkFrontFace face = (!effective_wireframe && bucket.key.mirrored)
                                 ? VK_FRONT_FACE_CLOCKWISE
                                 : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    vkw::CmdSetCullMode(device, cmd, cull);
    vkw::CmdSetFrontFace(device, cmd, face);
    vkw::CmdDrawIndexedIndirectCount(device, cmd, resources.ArgBuffer(slot, camera_set).Handle(),
                                     resources.ArgByteOffset(draw_list.CameraArgIndex(bucket)),
                                     resources.CountBuffer(slot, camera_set).Handle(),
                                     resources.CountByteOffset(draw_list.CameraCountIndex(bucket)),
                                     bucket.capacity, sizeof(VkDrawIndexedIndirectCommand));
  }
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
