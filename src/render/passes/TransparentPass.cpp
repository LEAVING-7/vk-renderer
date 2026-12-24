#include "render/passes/TransparentPass.hpp"

#include <array>

#include "asset/ModelData.hpp"
#include "core/GpuCommon.hpp"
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
                             const Scene &scene, const RenderScene &render_scene,
                             VkImageView shadow_view, VkSampler shadow_sampler, VkImageView ao_view,
                             std::int32_t selected_node, std::uint32_t slot,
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
  if (render_scene.Ready()) {
    vkw::CmdBindVertexBuffer(device, cmd, 0, render_scene.VertexBuffer().Handle(), 0);
    vkw::CmdBindIndexBuffer(device, cmd, render_scene.IndexBuffer().Handle(), 0,
                            render_scene.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);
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

    // Selection highlight: orange wireframe over the selected subtree.
    if (selected_node >= 0 && static_cast<std::size_t>(selected_node) < scene.NodeCount()) {
      bool chain_visible = true;
      for (std::int32_t node = selected_node; node >= 0;
           node = scene.Nodes().parent[static_cast<std::size_t>(node)]) {
        if (!scene.NodeVisible(node)) {
          chain_visible = false;
        }
      }
      if (chain_visible) {
        vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                             highlight_pipeline_.Handle());
        vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  highlight_pipeline_.Layout(), 0, resources.FrameSet(slot));
        vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  highlight_pipeline_.Layout(), 2, bindless.Set());
        const auto draw_subtree = [&](auto &&self, std::int32_t node_index) -> void {
          if (!scene.NodeVisible(node_index)) {
            return;
          }
          const auto index = static_cast<std::size_t>(node_index);
          const std::int32_t mesh_index = scene.Nodes().mesh[index];
          if (mesh_index >= 0
              && static_cast<std::size_t>(mesh_index) < scene.Model().meshes.size()) {
            const Mesh &mesh = scene.Model().meshes[static_cast<std::size_t>(mesh_index)];
            const PushConstants push = MakePushConstants(scene.WorldMatrix(node_index), 0);
            vkw::CmdPushConstants(device, cmd, highlight_pipeline_.Layout(),
                                  VK_SHADER_STAGE_VERTEX_BIT, push);
            for (const MeshPrimitive &primitive : mesh.primitives) {
              vkw::CmdDrawIndexed(device, cmd, primitive.index_count, 1, primitive.first_index, 0,
                                  0);
            }
          }
          for (const std::int32_t child : scene.Nodes().children[index]) {
            self(self, child);
          }
        };
        draw_subtree(draw_subtree, selected_node);
      }
    }
  }
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
