#pragma once

#include <cstdint>

#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

#include <volk.h>

namespace vkr {

// Owns the shared pipeline layout (set 0 frame / set 1 pass / set 2 bindless
// / set 3 materials) and every pipeline variant of the deferred renderer:
// the GBuffer geometry variants, the forward transparent pass, the deferred
// lighting and tonemap fullscreen passes, the selection highlight and the
// shadow pass.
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

  // GBuffer geometry variants (opaque + alpha-tested materials).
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

  // Forward transparent pass into the HDR target.
  [[nodiscard]]
  auto Transparent() const -> VkPipeline {
    return transparent_.Handle();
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

  [[nodiscard]]
  auto Shadow() const -> VkPipeline {
    return shadow_.Handle();
  }

  [[nodiscard]]
  auto WireframeAvailable() const -> bool {
    return wireframe_available_;
  }

 private:
  vkw::PipelineLayout layout_;
  vkw::GraphicsPipeline opaque_;
  vkw::GraphicsPipeline opaque_double_sided_;
  // CCW front face for mirrored (negative-determinant) nodes.
  vkw::GraphicsPipeline opaque_mirrored_;
  vkw::GraphicsPipeline transparent_;
  vkw::GraphicsPipeline wireframe_;
  vkw::GraphicsPipeline highlight_;
  vkw::GraphicsPipeline shadow_;
  vkw::GraphicsPipeline lighting_;
  vkw::GraphicsPipeline tonemap_;
  bool wireframe_available_ = false;
};

}  // namespace vkr
