#include "render/passes/TransparentPass.hpp"

#include <array>

#include "asset/ModelData.hpp"
#include "core/Log.hpp"
#include "forward_frag_spv.h"
#include "gbuffer_vert_spv.h"
#include "gpu/GpuCommon.hpp"
#include "highlight_frag_spv.h"
#include "highlight_vert_spv.h"
#include "render/ShaderLayout.hpp"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto TransparentPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  layout_ = layouts.Layout().Handle();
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
  const std::array<VkFormat, 1> hdr_formats = {kHdrFormat};
  if (vkw::GraphicsPipelineBuilder(layout_, std::span(highlight_vert_spv),
                                   std::span(highlight_frag_spv))
          .ColorFormats(hdr_formats)
          .DepthFormat(kDepthFormat)
          .VertexInput(bindings, attributes)
          .DepthTest(true)
          .DepthWrite(false)
          .DepthCompareOp(VK_COMPARE_OP_LESS_OR_EQUAL)
          .PolygonMode(VK_POLYGON_MODE_LINE)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, highlight_pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create highlight pipeline");
    return false;
  }
  return true;
}

void TransparentPass::Shutdown() {
  pipelines_.clear();
  highlight_pipeline_.Reset();
  layout_ = VK_NULL_HANDLE;
}

auto TransparentPass::EnsurePipeline(const vkw::Device &device, const RenderWorld &render_world,
                                     const Bucket &bucket) -> VkPipeline {
  const std::uint64_t key = (static_cast<std::uint64_t>(bucket.key.material_type) << 8U)
                            | static_cast<std::uint64_t>(bucket.key.blend);
  if (const auto it = pipelines_.find(key); it != pipelines_.end()) {
    return it->second.Handle();
  }
  const MaterialTypeInfo *info = render_world.MaterialTypes().Get(bucket.key.material_type);
  if (info == nullptr) {
    return VK_NULL_HANDLE;
  }
  const ShaderVariant &variant = info->variants[static_cast<std::size_t>(PassKind::kForward)];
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
  const std::array<VkFormat, 1> hdr_formats = {kHdrFormat};
  const bool blend = bucket.key.blend == BlendMode::kBlend;
  vkw::GraphicsPipeline pipeline;
  if (vkw::GraphicsPipelineBuilder(layout_, variant.vert, variant.frag)
          .ColorFormats(hdr_formats)
          .DepthFormat(kDepthFormat)
          .VertexInput(bindings, attributes)
          .DepthTest(true)
          .DepthWrite(!blend && info->depth_write)
          .CullMode(VK_CULL_MODE_NONE)
          .FrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
          .AlphaBlend(blend)
          .DynamicState(VK_DYNAMIC_STATE_CULL_MODE)
          .DynamicState(VK_DYNAMIC_STATE_FRONT_FACE)
          .Build(device, pipeline)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create forward pipeline for material type '{}'", info->id_string);
    return VK_NULL_HANDLE;
  }
  VkPipeline handle = pipeline.Handle();
  pipelines_.emplace(key, std::move(pipeline));
  return handle;
}

void TransparentPass::Record(VkCommandBuffer cmd, const vkw::Device &device,
                             const RenderTargets &targets, const FrameResources &resources,
                             const BindlessResources &bindless, const DrawList &draw_list,
                             const RenderWorld &render_world, VkImageView shadow_view,
                             VkSampler shadow_sampler, VkImageView ao_view,
                             std::span<const InstanceHandle> outlines, std::uint32_t slot,
                             FrameResources::IndirectSet camera_set) {
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(targets.HdrView(), vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F),
                               VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                               VK_IMAGE_LAYOUT_GENERAL),
  };
  const VkRenderingAttachmentInfo depth_attachment =
      vkw::MakeDepthAttachment(targets.DepthView(), 1.0F, VK_ATTACHMENT_LOAD_OP_LOAD,
                               VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL);
  vkw::CmdBeginRendering(device, cmd, targets.Extent(), attachments, &depth_attachment);
  vkw::CmdSetViewportScissor(device, cmd, targets.Extent());
  if (render_world.Ready()) {
    vkw::CmdBindVertexBuffer(device, cmd, 0, render_world.VertexBuffer().Handle(), 0);
    vkw::CmdBindIndexBuffer(device, cmd, render_world.IndexBuffer().Handle(), 0,
                            render_world.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);

    bool any_forward = false;
    for (const Bucket &bucket : draw_list.Buckets()) {
      if (bucket.pass == BucketPass::kForward && bucket.capacity > 0) {
        any_forward = true;
        break;
      }
    }
    if (any_forward) {
      vkw::DescriptorWriter writer;
      writer.CombinedImageSampler(5, shadow_view, shadow_sampler).SampledImage(7, ao_view);
      vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0,
                                resources.FrameSet(slot));
      vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 2,
                                bindless.Set());
      writer.Push(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 1);
      VkPipeline bound_pipeline = VK_NULL_HANDLE;
      for (const Bucket &bucket : draw_list.Buckets()) {
        if (bucket.pass != BucketPass::kForward || bucket.capacity == 0) {
          continue;
        }
        const VkPipeline pipeline = EnsurePipeline(device, render_world, bucket);
        if (pipeline == VK_NULL_HANDLE) {
          continue;
        }
        if (pipeline != bound_pipeline) {
          vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
          bound_pipeline = pipeline;
        }
        const VkCullModeFlags cull =
            bucket.key.cull == BucketCull::kNone ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
        const VkFrontFace face =
            bucket.key.mirrored ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
        vkw::CmdSetCullMode(device, cmd, cull);
        vkw::CmdSetFrontFace(device, cmd, face);
        vkw::CmdDrawIndexedIndirectCount(
            device, cmd, resources.ArgBuffer(slot, camera_set).Handle(),
            resources.ArgByteOffset(draw_list.CameraArgIndex(bucket)),
            resources.CountBuffer(slot, camera_set).Handle(),
            resources.CountByteOffset(draw_list.CameraCountIndex(bucket)), bucket.capacity,
            sizeof(VkDrawIndexedIndirectCommand));
      }
    }

    // Selection outline: orange wireframe over every draw item belonging to
    // the requested instance handles (the runtime expands a selected entity
    // subtree into instance handles).
    if (!outlines.empty() && highlight_pipeline_) {
      auto is_outlined = [&outlines](InstanceHandle handle) -> bool {
        for (const InstanceHandle candidate : outlines) {
          if (candidate == handle) {
            return true;
          }
        }
        return false;
      };
      bool bound = false;
      for (const DrawItem &item : draw_list.Items()) {
        if (!item.active || !is_outlined(item.instance_handle)) {
          continue;
        }
        if (!bound) {
          vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                               highlight_pipeline_.Handle());
          vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    highlight_pipeline_.Layout(), 0, resources.FrameSet(slot));
          vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    highlight_pipeline_.Layout(), 2, bindless.Set());
          bound = true;
        }
        PushConstants push{};
        push.model = item.instance.model;
        push.normal_col0 = item.instance.normal_col0;
        push.normal_col1 = item.instance.normal_col1;
        push.normal_col2 = item.instance.normal_col2;
        push.material_index = 0;
        vkw::CmdPushConstants(device, cmd, highlight_pipeline_.Layout(), VK_SHADER_STAGE_VERTEX_BIT,
                              push);
        vkw::CmdDrawIndexed(device, cmd, item.index_count, 1, item.first_index, item.vertex_offset,
                            0);
      }
    }
  }
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
