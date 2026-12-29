#include "render/passes/TransparentPass.hpp"

#include <array>

#include "asset/ModelData.hpp"
#include "gpu/GpuCommon.hpp"
#include "core/Log.hpp"
#include "forward_frag_spv.h"
#include "gbuffer_vert_spv.h"
#include "highlight_frag_spv.h"
#include "highlight_vert_spv.h"
#include "render/ShaderLayout.hpp"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

auto TransparentPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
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
  const std::array<VkFormat, 1> hdr_formats = {kHdrFormat};
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(gbuffer_vert_spv),
                                   std::span(forward_frag_spv))
          .ColorFormats(hdr_formats)
          .DepthFormat(kDepthFormat)
          .VertexInput(bindings, attributes)
          .DepthTest(true)
          .DepthWrite(false)
          .CullMode(VK_CULL_MODE_NONE)
          .FrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
          .AlphaBlend(true)
          .Build(device, transparent_pipeline_)
      != VK_SUCCESS) {
    vkr::log::Error("failed to create transparent pipeline");
    return false;
  }
  if (vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(highlight_vert_spv),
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
  highlight_pipeline_.Reset();
  transparent_pipeline_.Reset();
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
                               VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_GENERAL);
  vkw::CmdBeginRendering(device, cmd, targets.Extent(), attachments, &depth_attachment);
  vkw::CmdSetViewportScissor(device, cmd, targets.Extent());
  if (render_world.Ready()) {
    vkw::CmdBindVertexBuffer(device, cmd, 0, render_world.VertexBuffer().Handle(), 0);
    vkw::CmdBindIndexBuffer(device, cmd, render_world.IndexBuffer().Handle(), 0,
                            render_world.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);
    const std::uint32_t transparent_items = draw_list.CategoryCount(DrawCategory::kTransparent);
    if (transparent_items > 0) {
      const VkDescriptorImageInfo shadow_info{
          .sampler = shadow_sampler,
          .imageView = shadow_view,
          .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
      };
      const VkDescriptorImageInfo ao_info{.imageView = ao_view,
                                          .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
      const std::array<VkWriteDescriptorSet, 2> writes = {{
          VkWriteDescriptorSet{
              .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
              .dstBinding = 5,
              .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
              .pImageInfo = &shadow_info,
          },
          VkWriteDescriptorSet{
              .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
              .dstBinding = 7,
              .descriptorCount = 1,
              .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
              .pImageInfo = &ao_info,
          },
      }};
      vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                           transparent_pipeline_.Handle());
      vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                transparent_pipeline_.Layout(), 0, resources.FrameSet(slot));
      vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                transparent_pipeline_.Layout(), 2, bindless.Set());
      vkw::CmdPushDescriptors(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              transparent_pipeline_.Layout(), 1,
                              std::span(writes.data(), writes.size()));
      const std::uint32_t transparent_index =
          static_cast<std::uint32_t>(DrawCategory::kTransparent);
      device->vkCmdDrawIndexedIndirectCount(
          cmd, resources.ArgBuffer(slot, camera_set).Handle(),
          resources.ArgOffset(transparent_index), resources.CountBuffer(slot, camera_set).Handle(),
          resources.CountOffset(transparent_index), resources.Capacity(),
          sizeof(VkDrawIndexedIndirectCommand));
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
        vkw::CmdDrawIndexed(device, cmd, item.index_count, 1, item.first_index,
                            item.vertex_offset, 0);
      }
    }
  }
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
