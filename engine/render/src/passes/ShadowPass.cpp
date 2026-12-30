#include "render/passes/ShadowPass.hpp"

#include <array>

#include "asset/ModelData.hpp"
#include "core/Log.hpp"
#include "gpu/GpuCommon.hpp"
#include "render/ShaderLayout.hpp"
#include "shadow_frag_spv.h"
#include "shadow_vert_spv.h"
#include "vkw/Commands.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {
namespace {

auto MakeLayerView(vkw::Allocator &allocator, const vkw::Image &image, std::uint32_t layer)
    -> vkw::ImageView {
  const VkImageViewCreateInfo info{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image.Handle(),
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = kDepthFormat,
      .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, layer, 1},
  };
  return allocator.CreateImageView(info);
}

}  // namespace

auto ShadowPass::Init(const vkw::Device &device, const PassLayouts &layouts,
                      vkw::Allocator &allocator, vkw::Uploader &uploader) -> bool {
  Shutdown();
  const VkImageCreateInfo image_info{
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = kDepthFormat,
      .extent = {kShadowMapSize, kShadowMapSize, 1},
      .mipLevels = 1,
      .arrayLayers = kCascadeCount,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
  };
  image_ = allocator.CreateImage(image_info);
  if (!image_) {
    vkr::log::Error("failed to create shadow cascade image");
    return false;
  }
  const VkImageViewCreateInfo array_view_info{
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image_.Handle(),
      .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
      .format = kDepthFormat,
      .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, kCascadeCount},
  };
  array_view_ = allocator.CreateImageView(array_view_info);
  for (std::uint32_t cascade = 0; cascade < kCascadeCount; ++cascade) {
    layer_views_[cascade] = MakeLayerView(allocator, image_, cascade);
    if (!layer_views_[cascade]) {
      vkr::log::Error("failed to create shadow cascade layer view");
      return false;
    }
  }
  if (!array_view_) {
    return false;
  }
  const VkSamplerCreateInfo sampler_info{
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_LINEAR,
      .minFilter = VK_FILTER_LINEAR,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .anisotropyEnable = VK_FALSE,
      .maxAnisotropy = 1.0F,
      .compareEnable = VK_TRUE,
      .compareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
      .minLod = 0.0F,
      .maxLod = 0.0F,
      .borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK,
      .unnormalizedCoordinates = VK_FALSE,
  };
  sampler_ = allocator.CreateSampler(sampler_info);
  if (!sampler_) {
    return false;
  }
  std::uint64_t value = 0;
  if (uploader.Record([&device, this](VkCommandBuffer cmd) {
        vkw::CmdInitImageGeneral(device, cmd, image_.Handle(), VK_IMAGE_ASPECT_DEPTH_BIT);
      }) != VK_SUCCESS
      || uploader.Flush(value) != VK_SUCCESS || uploader.Wait(value) != VK_SUCCESS) {
    vkr::log::Error("failed to transition shadow map to GENERAL");
    return false;
  }

  const std::array<VkVertexInputBindingDescription, 1> bindings = {
      VkVertexInputBindingDescription{.binding = 0,
                                      .stride = static_cast<std::uint32_t>(sizeof(Vertex)),
                                      .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
  };
  const std::array<VkVertexInputAttributeDescription, 1> attributes = {
      VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
  };
  return vkw::GraphicsPipelineBuilder(layouts.Layout().Handle(), std::span(shadow_vert_spv),
                                      std::span(shadow_frag_spv))
             .DepthFormat(kDepthFormat)
             .VertexInput(bindings, attributes)
             .DepthTest(true)
             .DepthWrite(true)
             .CullMode(VK_CULL_MODE_NONE)
             .Build(device, pipeline_)
         == VK_SUCCESS;
}

void ShadowPass::Shutdown() {
  pipeline_.Reset();
  sampler_.Reset();
  for (vkw::ImageView &view : layer_views_) {
    view.Reset();
  }
  array_view_.Reset();
  image_.Reset();
}

void ShadowPass::Record(VkCommandBuffer cmd, const vkw::Device &device,
                        const FrameResources &resources, const BindlessResources &bindless,
                        const RenderWorld &render_world, std::uint32_t slot,
                        const std::array<glm::mat4, kCascadeCount> &light_view_proj) {
  if (!render_world.Ready() || !pipeline_) {
    return;
  }
  const VkExtent2D extent{kShadowMapSize, kShadowMapSize};
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 0,
                            resources.FrameSet(slot));
  vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Layout(), 2,
                            bindless.Set());
  vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Handle());
  vkw::CmdBindVertexBuffer(device, cmd, 0, render_world.VertexBuffer().Handle(), 0);
  vkw::CmdBindIndexBuffer(device, cmd, render_world.IndexBuffer().Handle(), 0,
                          render_world.IndexBuffer().Size(), VK_INDEX_TYPE_UINT32);
  for (std::uint32_t cascade = 0; cascade < kCascadeCount; ++cascade) {
    const VkRenderingAttachmentInfo attachment =
        vkw::MakeDepthAttachment(layer_views_[cascade].Handle(), 1.0F, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                 VK_ATTACHMENT_STORE_OP_STORE, VK_IMAGE_LAYOUT_GENERAL);
    vkw::CmdBeginRendering(device, cmd, extent, {}, &attachment);
    vkw::CmdSetViewportScissor(device, cmd, extent);
    vkw::CmdPushConstants(device, cmd, pipeline_.Layout(), VK_SHADER_STAGE_VERTEX_BIT,
                          light_view_proj[cascade]);
    const std::uint32_t arg_index = FrameResources::kShadowArgBase + cascade;
    vkw::CmdDrawIndexedIndirectCount(
        device, cmd, resources.ArgBuffer(slot, FrameResources::IndirectSet::kCull).Handle(),
        resources.ArgOffset(arg_index),
        resources.CountBuffer(slot, FrameResources::IndirectSet::kCull).Handle(),
        resources.CountOffset(arg_index), resources.Capacity(),
        sizeof(VkDrawIndexedIndirectCommand));
    vkw::CmdEndRendering(device, cmd);
  }
}

}  // namespace vkr
