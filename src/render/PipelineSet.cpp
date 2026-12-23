#include "render/PipelineSet.hpp"

#include <array>
#include <cstddef>
#include <span>

#include "core/GpuCommon.hpp"
#include "forward_frag_spv.h"
#include "fullscreen_vert_spv.h"
#include "gbuffer_frag_spv.h"
#include "highlight_frag_spv.h"
#include "highlight_vert_spv.h"
#include "indirect_vert_spv.h"
#include "instanced_vert_spv.h"
#include "lighting_frag_spv.h"
#include "render/ShaderLayout.hpp"
#include "scene/GltfLoader.hpp"
#include "shadow_frag_spv.h"
#include "shadow_indirect_vert_spv.h"
#include "shadow_instanced_vert_spv.h"
#include "tonemap_frag_spv.h"
#include "vkw/DebugUtils.hpp"

namespace vkr {
namespace {

// Vertex input for the instanced draw mode: binding 0 is the mega vertex
// buffer, binding 1 is the per-instance data record (model columns at
// locations 4-7, normal columns at 8-10, material index at 11).
constexpr std::array<VkVertexInputBindingDescription, 2> kInstancedBindings = {
    VkVertexInputBindingDescription{.binding = 0,
                                    .stride = static_cast<std::uint32_t>(sizeof(GltfVertex)),
                                    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
    VkVertexInputBindingDescription{.binding = 1,
                                    .stride = static_cast<std::uint32_t>(sizeof(InstanceData)),
                                    .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};

constexpr std::array<VkVertexInputAttributeDescription, 12> kInstancedAttributes = {
    VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
    VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT,
                                      static_cast<std::uint32_t>(offsetof(GltfVertex, normal))},
    VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT,
                                      static_cast<std::uint32_t>(offsetof(GltfVertex, uv))},
    VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
                                      static_cast<std::uint32_t>(offsetof(GltfVertex, tangent))},
    VkVertexInputAttributeDescription{4, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
                                      static_cast<std::uint32_t>(offsetof(InstanceData, model))},
    VkVertexInputAttributeDescription{
        5, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        static_cast<std::uint32_t>(offsetof(InstanceData, model)) + 16},
    VkVertexInputAttributeDescription{
        6, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        static_cast<std::uint32_t>(offsetof(InstanceData, model)) + 32},
    VkVertexInputAttributeDescription{
        7, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        static_cast<std::uint32_t>(offsetof(InstanceData, model)) + 48},
    VkVertexInputAttributeDescription{
        8, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        static_cast<std::uint32_t>(offsetof(InstanceData, normal_col0))},
    VkVertexInputAttributeDescription{
        9, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        static_cast<std::uint32_t>(offsetof(InstanceData, normal_col1))},
    VkVertexInputAttributeDescription{
        10, 1, VK_FORMAT_R32G32B32A32_SFLOAT,
        static_cast<std::uint32_t>(offsetof(InstanceData, normal_col2))},
    VkVertexInputAttributeDescription{
        11, 1, VK_FORMAT_R32_UINT,
        static_cast<std::uint32_t>(offsetof(InstanceData, material_index))},
};

}  // namespace

auto PipelineSet::Init(const vkw::Device &device, VkFormat swapchain_format,
                       const vkw::DescriptorSetLayout &frame_layout,
                       const vkw::DescriptorSetLayout &pass_layout,
                       const vkw::DescriptorSetLayout &bindless_layout,
                       const vkw::DescriptorSetLayout &material_layout) -> bool {
  const std::array<VkDescriptorSetLayout, 4> set_layouts = {
      frame_layout.Handle(), pass_layout.Handle(), bindless_layout.Handle(),
      material_layout.Handle()};
  if (layout_.Init(device, set_layouts, VK_SHADER_STAGE_VERTEX_BIT,
                   static_cast<std::uint32_t>(sizeof(PushConstants)))
      != VK_SUCCESS) {
    return false;
  }

  const std::array<VkVertexInputBindingDescription, 1> bindings = {
      VkVertexInputBindingDescription{.binding = 0,
                                      .stride = static_cast<std::uint32_t>(sizeof(GltfVertex)),
                                      .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
  };
  const std::array<VkVertexInputAttributeDescription, 4> attributes = {
      VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
      VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT,
                                        static_cast<std::uint32_t>(offsetof(GltfVertex, normal))},
      VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT,
                                        static_cast<std::uint32_t>(offsetof(GltfVertex, uv))},
      VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
                                        static_cast<std::uint32_t>(offsetof(GltfVertex, tangent))},
  };
  const std::array<VkFormat, kGBufferCount> gbuffer_formats = {
      kGBufferFormat, kGBufferFormat, kGBufferFormat, kGBufferMaterialIdFormat};
  const std::array<VkFormat, 1> hdr_formats = {kHdrFormat};
  const std::array<VkFormat, 1> swapchain_formats = {swapchain_format};

  auto make_gbuffer_builder = [&]() {
    return vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(indirect_vert_spv),
                                        std::span(gbuffer_frag_spv))
        .ColorFormats(gbuffer_formats)
        .DepthFormat(kDepthFormat)
        .VertexInput(bindings, attributes)
        .DepthTest(true)
        .FrontFace(VK_FRONT_FACE_CLOCKWISE);
  };
  auto make_gbuffer_instanced_builder = [&]() {
    return vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(instanced_vert_spv),
                                        std::span(gbuffer_frag_spv))
        .ColorFormats(gbuffer_formats)
        .DepthFormat(kDepthFormat)
        .VertexInput(kInstancedBindings, kInstancedAttributes)
        .DepthTest(true)
        .FrontFace(VK_FRONT_FACE_CLOCKWISE);
  };
  if (make_gbuffer_builder().CullMode(VK_CULL_MODE_BACK_BIT).DepthWrite(true).Build(device, opaque_)
      != VK_SUCCESS) {
    return false;
  }
  if (make_gbuffer_builder()
          .CullMode(VK_CULL_MODE_NONE)
          .DepthWrite(true)
          .Build(device, opaque_double_sided_)
      != VK_SUCCESS) {
    return false;
  }
  // Mirrored nodes (negative determinant) flip screen-space winding, so the
  // single-sided variant needs the opposite front face.
  if (make_gbuffer_builder()
          .CullMode(VK_CULL_MODE_BACK_BIT)
          .FrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
          .DepthWrite(true)
          .Build(device, opaque_mirrored_)
      != VK_SUCCESS) {
    return false;
  }
  wireframe_available_ = make_gbuffer_builder()
                             .CullMode(VK_CULL_MODE_NONE)
                             .DepthWrite(true)
                             .PolygonMode(VK_POLYGON_MODE_LINE)
                             .Build(device, wireframe_)
                         == VK_SUCCESS;
  if (make_gbuffer_instanced_builder()
          .CullMode(VK_CULL_MODE_BACK_BIT)
          .DepthWrite(true)
          .Build(device, opaque_instanced_)
      != VK_SUCCESS) {
    return false;
  }
  if (make_gbuffer_instanced_builder()
          .CullMode(VK_CULL_MODE_NONE)
          .DepthWrite(true)
          .Build(device, opaque_double_sided_instanced_)
      != VK_SUCCESS) {
    return false;
  }
  if (make_gbuffer_instanced_builder()
          .CullMode(VK_CULL_MODE_BACK_BIT)
          .FrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
          .DepthWrite(true)
          .Build(device, opaque_mirrored_instanced_)
      != VK_SUCCESS) {
    return false;
  }
  wireframe_instanced_available_ = make_gbuffer_instanced_builder()
                                       .CullMode(VK_CULL_MODE_NONE)
                                       .DepthWrite(true)
                                       .PolygonMode(VK_POLYGON_MODE_LINE)
                                       .Build(device, wireframe_instanced_)
                                   == VK_SUCCESS;

  // Transparent objects shade forward (linear HDR, alpha blended) after the
  // deferred lighting pass; the tonemap pass finishes them.
  if (vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(indirect_vert_spv),
                                   std::span(forward_frag_spv))
          .ColorFormats(hdr_formats)
          .DepthFormat(kDepthFormat)
          .VertexInput(bindings, attributes)
          .DepthTest(true)
          .DepthWrite(false)
          .CullMode(VK_CULL_MODE_NONE)
          .FrontFace(VK_FRONT_FACE_CLOCKWISE)
          .AlphaBlend(true)
          .Build(device, transparent_)
      != VK_SUCCESS) {
    return false;
  }
  if (vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(instanced_vert_spv),
                                   std::span(forward_frag_spv))
          .ColorFormats(hdr_formats)
          .DepthFormat(kDepthFormat)
          .VertexInput(kInstancedBindings, kInstancedAttributes)
          .DepthTest(true)
          .DepthWrite(false)
          .CullMode(VK_CULL_MODE_NONE)
          .FrontFace(VK_FRONT_FACE_CLOCKWISE)
          .AlphaBlend(true)
          .Build(device, transparent_instanced_)
      != VK_SUCCESS) {
    return false;
  }

  // Deferred lighting: fullscreen triangle, GBuffer -> HDR, no depth state.
  if (vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(fullscreen_vert_spv),
                                   std::span(lighting_frag_spv))
          .ColorFormats(hdr_formats)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, lighting_)
      != VK_SUCCESS) {
    return false;
  }
  // Final tonemap: HDR -> swapchain, same fullscreen vertex shader.
  if (vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(fullscreen_vert_spv),
                                   std::span(tonemap_frag_spv))
          .ColorFormats(swapchain_formats)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, tonemap_)
      != VK_SUCCESS) {
    return false;
  }

  // Selection overlay: orange lines over the selected subtree (LEQUAL so the
  // lines survive the depth they were drawn at), rendered into HDR before
  // tonemapping so occlusion against the GBuffer depth is preserved.
  // Legacy push-constant draws in both draw modes (debug-only path).
  if (vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(highlight_vert_spv),
                                   std::span(highlight_frag_spv))
          .ColorFormats(hdr_formats)
          .DepthFormat(kDepthFormat)
          .VertexInput(bindings, attributes)
          .DepthTest(true)
          .DepthWrite(false)
          .DepthCompareOp(VK_COMPARE_OP_LESS_OR_EQUAL)
          .PolygonMode(VK_POLYGON_MODE_LINE)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, highlight_)
      != VK_SUCCESS) {
    return false;
  }
  // Depth-only shadow pass (no color attachments; same layout/vertex input).
  if (vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(shadow_indirect_vert_spv),
                                   std::span(shadow_frag_spv))
          .DepthFormat(kDepthFormat)
          .VertexInput(bindings, attributes)
          .DepthTest(true)
          .DepthWrite(true)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, shadow_)
      != VK_SUCCESS) {
    return false;
  }
  // Instanced shadow variant: position + model columns only.
  const std::array<VkVertexInputAttributeDescription, 5> shadow_instanced_attributes = {
      VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
      VkVertexInputAttributeDescription{4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
      VkVertexInputAttributeDescription{5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16},
      VkVertexInputAttributeDescription{6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
      VkVertexInputAttributeDescription{7, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48},
  };
  if (vkw::GraphicsPipelineBuilder(layout_.Handle(), std::span(shadow_instanced_vert_spv),
                                   std::span(shadow_frag_spv))
          .DepthFormat(kDepthFormat)
          .VertexInput(kInstancedBindings, shadow_instanced_attributes)
          .DepthTest(true)
          .DepthWrite(true)
          .CullMode(VK_CULL_MODE_NONE)
          .Build(device, shadow_instanced_)
      != VK_SUCCESS) {
    return false;
  }
  vkw::SetObjectName(device, shadow_.Handle(), "mesh.shadow");
  vkw::SetObjectName(device, shadow_instanced_.Handle(), "mesh.shadow_instanced");
  vkw::SetObjectName(device, opaque_.Handle(), "deferred.gbuffer");
  vkw::SetObjectName(device, opaque_double_sided_.Handle(), "deferred.gbuffer_double_sided");
  vkw::SetObjectName(device, opaque_mirrored_.Handle(), "deferred.gbuffer_mirrored");
  vkw::SetObjectName(device, transparent_.Handle(), "deferred.transparent");
  vkw::SetObjectName(device, lighting_.Handle(), "deferred.lighting");
  vkw::SetObjectName(device, tonemap_.Handle(), "deferred.tonemap");
  return true;
}

void PipelineSet::Shutdown() {
  tonemap_.Reset();
  lighting_.Reset();
  shadow_instanced_.Reset();
  shadow_.Reset();
  highlight_.Reset();
  wireframe_instanced_.Reset();
  wireframe_.Reset();
  opaque_mirrored_instanced_.Reset();
  opaque_mirrored_.Reset();
  transparent_instanced_.Reset();
  transparent_.Reset();
  opaque_double_sided_instanced_.Reset();
  opaque_double_sided_.Reset();
  opaque_instanced_.Reset();
  opaque_.Reset();
  layout_.Reset();
}

}  // namespace vkr
