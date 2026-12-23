#pragma once

#include <cstdint>

#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

#include <volk.h>

namespace vkr {

// Owns the shared pipeline layout (set 0 frame / set 1 pass / set 2 bindless
// / set 3 materials) and every pipeline variant of the deferred renderer.
// Scene pipelines come in two draw-mode flavours sharing the same fragment
// stages: indirect (per-instance data from the set-0 SSBO, drawn with
// vkCmdDrawIndexedIndirect) and instanced (per-instance data as vertex-input
// attributes, drawn with vkCmdDrawIndexed). Lighting/tonemap/highlight are
// mode-independent (highlight keeps legacy push-constant draws).
class PipelineSet final {
 public:
  PipelineSet() = default;
  PipelineSet(const PipelineSet &) = delete;
  auto operator=(const PipelineSet &) -> PipelineSet & = delete;
  ~PipelineSet() = default;

  // Creates the pipeline layout from the four descriptor set layouts and
  // builds all variants. `swapchain_format` is only used by the tonemap
  // pass; GBuffer/HDR formats come from GpuCommon.hpp.
  auto Init(const vkw::Device &device, VkFormat swapchain_format,
            const vkw::DescriptorSetLayout &frame_layout,
            const vkw::DescriptorSetLayout &pass_layout,
            const vkw::DescriptorSetLayout &bindless_layout,
            const vkw::DescriptorSetLayout &material_layout) -> bool;
  void Shutdown();

  [[nodiscard]]
  auto Layout() -> vkw::PipelineLayout & {
    return layout_;
  }

  [[nodiscard]]
  auto Layout() const -> const vkw::PipelineLayout & {
    return layout_;
  }

  // GBuffer geometry variants (opaque + alpha-tested materials), indirect.
  [[nodiscard]]
  auto Opaque() const -> VkPipeline {
    return opaque_.Handle();
  }

  [[nodiscard]]
  auto OpaqueDoubleSided() const -> VkPipeline {
    return opaque_double_sided_.Handle();
  }

  [[nodiscard]]
  auto OpaqueMirrored() const -> VkPipeline {
    return opaque_mirrored_.Handle();
  }

  [[nodiscard]]
  auto Wireframe() const -> VkPipeline {
    return wireframe_.Handle();
  }

  // Instanced-draw counterparts of the GBuffer variants above.
  [[nodiscard]]
  auto OpaqueInstanced() const -> VkPipeline {
    return opaque_instanced_.Handle();
  }

  [[nodiscard]]
  auto OpaqueDoubleSidedInstanced() const -> VkPipeline {
    return opaque_double_sided_instanced_.Handle();
  }

  [[nodiscard]]
  auto OpaqueMirroredInstanced() const -> VkPipeline {
    return opaque_mirrored_instanced_.Handle();
  }

  [[nodiscard]]
  auto WireframeInstanced() const -> VkPipeline {
    return wireframe_instanced_.Handle();
  }

  // Forward transparent pass into the HDR target (indirect / instanced).
  [[nodiscard]]
  auto Transparent() const -> VkPipeline {
    return transparent_.Handle();
  }

  [[nodiscard]]
  auto TransparentInstanced() const -> VkPipeline {
    return transparent_instanced_.Handle();
  }

  // Deferred lighting (GBuffer -> HDR) and final tonemap (HDR -> swapchain).
  [[nodiscard]]
  auto Lighting() const -> VkPipeline {
    return lighting_.Handle();
  }

  [[nodiscard]]
  auto Tonemap() const -> VkPipeline {
    return tonemap_.Handle();
  }

  [[nodiscard]]
  auto Highlight() const -> VkPipeline {
    return highlight_.Handle();
  }

  // Depth-only shadow pass (indirect / instanced).
  [[nodiscard]]
  auto Shadow() const -> VkPipeline {
    return shadow_.Handle();
  }

  [[nodiscard]]
  auto ShadowInstanced() const -> VkPipeline {
    return shadow_instanced_.Handle();
  }

  [[nodiscard]]
  auto WireframeAvailable() const -> bool {
    return wireframe_available_;
  }

  [[nodiscard]]
  auto WireframeInstancedAvailable() const -> bool {
    return wireframe_instanced_available_;
  }

 private:
  vkw::PipelineLayout layout_;
  // Indirect variants (instance data from SSBO).
  vkw::GraphicsPipeline opaque_;
  vkw::GraphicsPipeline opaque_double_sided_;
  // CCW front face for mirrored (negative-determinant) nodes.
  vkw::GraphicsPipeline opaque_mirrored_;
  vkw::GraphicsPipeline transparent_;
  vkw::GraphicsPipeline wireframe_;
  vkw::GraphicsPipeline shadow_;
  // Instanced variants (instance data as vertex input).
  vkw::GraphicsPipeline opaque_instanced_;
  vkw::GraphicsPipeline opaque_double_sided_instanced_;
  vkw::GraphicsPipeline opaque_mirrored_instanced_;
  vkw::GraphicsPipeline transparent_instanced_;
  vkw::GraphicsPipeline wireframe_instanced_;
  vkw::GraphicsPipeline shadow_instanced_;
  // Mode-independent passes.
  vkw::GraphicsPipeline highlight_;
  vkw::GraphicsPipeline lighting_;
  vkw::GraphicsPipeline tonemap_;
  bool wireframe_available_ = false;
  bool wireframe_instanced_available_ = false;
};

}  // namespace vkr
