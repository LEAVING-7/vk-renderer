#pragma once

#include <cstdint>
#include <vector>

#include "render/BindlessResources.hpp"
#include "scene/GltfLoader.hpp"
#include "scene/TextureLoader.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"

#include <volk.h>

namespace vkr {

// One uploaded texture (image + view + sampler) plus its generational
// bindless handles into descriptor set 2 (sampled images / samplers).
// `valid` stays false when decoding or uploading failed so material slots
// fall back to dummies.
struct GpuTexture {
  vkw::Image image;
  vkw::ImageView view;
  vkw::Sampler sampler;
  bool valid = false;
  BindlessResources::SampledHandle bindless_image{};
  BindlessResources::SamplerHandle bindless_sampler{};

  // Shader-facing bindless indices (descriptor array elements); 0 (the
  // registry dummy) when unregistered.
  [[nodiscard]]
  auto BindlessImageIndex() const -> std::uint32_t {
    return bindless_image ? bindless_image.index : 0U;
  }

  [[nodiscard]]
  auto BindlessSamplerIndex() const -> std::uint32_t {
    return bindless_sampler ? bindless_sampler.index : 0U;
  }
};

// CPU-side per-material info the renderer needs for pass/pipeline selection.
// All shader-visible material data lives in the MaterialData SSBO (set 3).
struct GpuMaterial {
  GltfAlphaMode alpha_mode = GltfAlphaMode::kOpaque;
  bool double_sided = false;
};

// Owns the GPU-side scene: merged vertex/index buffers, textures (with
// solid-color dummies for missing slots, registered in the bindless set 2)
// and the material SSBO backing set 3. The caller owns the descriptor pool
// the material set is allocated from and must destroy it after Shutdown().
class SceneGpu final {
 public:
  // Uploads buffers/textures, registers every texture (and dummy) in
  // `bindless`, then builds the material SSBO and binds it into a new set 3
  // allocated from the scene's own material descriptor pool. The textures must
  // already have been cleared from the registry by the caller (see
  // BindlessResources::Clear). Called by the external SceneAssets uploader.
  auto Upload(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
              BindlessResources &bindless, const vkw::DescriptorSetLayout &material_layout,
              const GltfScene &scene) -> bool;

  // Uploads one texture image/view/sampler (also used for the procedural
  // environment); does not register it in the bindless set. Staging buffers
  // for multi-level uploads are retained until Shutdown().
  auto UploadTexture(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
                     const TextureData &data, const GltfSampler &sampler) -> GpuTexture;

  // Unregisters every held texture from `bindless` (invalidating their
  // handles and returning the slots to the free lists), then destroys the
  // GPU resources. Requires an idle device; `bindless` must outlive the
  // call.
  void Shutdown(BindlessResources &bindless);

  // False when scene upload failed and no drawable buffers exist.
  [[nodiscard]]
  auto Ready() const -> bool {
    return static_cast<bool>(vertex_buffer_);
  }

  [[nodiscard]]
  auto VertexBuffer() const -> const vkw::Buffer & {
    return vertex_buffer_;
  }

  [[nodiscard]]
  auto IndexBuffer() const -> const vkw::Buffer & {
    return index_buffer_;
  }

  [[nodiscard]]
  auto Materials() const -> const std::vector<GpuMaterial> & {
    return materials_;
  }

  // Descriptor set 3 (material SSBO); empty before the first Upload().
  [[nodiscard]]
  auto MaterialSet() const -> const vkw::DescriptorSet & {
    return material_set_;
  }

 private:
  // Registers a valid texture's view/sampler in the bindless set and stores
  // the indices on it. Returns false when the registry is full.
  auto RegisterTexture(BindlessResources &bindless, GpuTexture &texture) -> bool;

  vkw::Buffer vertex_buffer_;
  vkw::Buffer index_buffer_;
  // Staging buffers for multi-level texture uploads, kept alive until the
  // uploader batch recording them has been waited on.
  std::vector<vkw::Buffer> pending_staging_;
  std::vector<GpuMaterial> materials_;
  // Parallel to GltfScene::textures; invalid entries fall back to the dummies.
  std::vector<GpuTexture> textures_;
  GpuTexture dummy_srgb_;
  GpuTexture dummy_linear_;
  GpuTexture dummy_black_;
  GpuTexture dummy_normal_;
  // Material SSBO (set 3, binding 0), its descriptor set and dedicated pool.
  vkw::Buffer material_buffer_;
  vkw::DescriptorPool material_pool_;
  vkw::DescriptorSet material_set_;
};

}  // namespace vkr
