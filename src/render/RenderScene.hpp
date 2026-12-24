#pragma once

#include <cstdint>
#include <vector>

#include "asset/ModelData.hpp"
#include "asset/TextureLoader.hpp"
#include "gpu/BindlessResources.hpp"
#include "gpu/MaterialTable.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"

#include <volk.h>

namespace vkr {

// Uploaded texture (image + view + sampler) plus its bindless handles.
struct GpuTexture {
  vkw::Image image;
  vkw::ImageView view;
  vkw::Sampler sampler;
  bool valid = false;
  BindlessResources::SampledHandle bindless_image{};
  BindlessResources::SamplerHandle bindless_sampler{};

  [[nodiscard]]
  auto BindlessImageIndex() const -> std::uint32_t {
    return bindless_image ? bindless_image.index : 0U;
  }

  [[nodiscard]]
  auto BindlessSamplerIndex() const -> std::uint32_t {
    return bindless_sampler ? bindless_sampler.index : 0U;
  }
};

// CPU-side per-material pass selection data.
struct GpuMaterial {
  AlphaMode alpha_mode = AlphaMode::kOpaque;
  bool double_sided = false;
};

// GPU-side scene resources built from an immutable ModelData: merged
// vertex/index buffers, bindless-registered textures and a reserved range in
// the global material table (accessed by BDA). Shutdown() assumes all GPU
// work using these resources has completed; scene reload defers it through
// the timeline DeletionQueue.
class RenderScene final {
 public:
  RenderScene() = default;
  RenderScene(const RenderScene &) = delete;
  auto operator=(const RenderScene &) -> RenderScene & = delete;
  ~RenderScene() = default;

  auto Upload(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
              BindlessResources &bindless, MaterialTable &materials, const ModelData &model)
      -> bool;

  // Uploads one texture (also used for solid dummies); does not register it.
  auto UploadTexture(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
                     const TextureData &data, const Sampler &sampler) -> GpuTexture;

  // Unregisters textures and releases the reserved material range.
  void Shutdown(BindlessResources &bindless, MaterialTable &materials);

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

  [[nodiscard]]
  auto MaterialBaseIndex() const -> std::uint32_t {
    return material_base_;
  }

  [[nodiscard]]
  auto MaterialCount() const -> std::uint32_t {
    return material_count_;
  }

 private:
  auto RegisterTexture(BindlessResources &bindless, GpuTexture &texture) -> bool;

  vkw::Buffer vertex_buffer_;
  vkw::Buffer index_buffer_;
  std::vector<vkw::Buffer> pending_staging_;
  std::vector<GpuMaterial> materials_;
  std::vector<GpuTexture> textures_;
  GpuTexture dummy_srgb_;
  GpuTexture dummy_linear_;
  GpuTexture dummy_black_;
  GpuTexture dummy_normal_;
  std::uint32_t material_base_ = 0;
  std::uint32_t material_count_ = 0;
  bool material_reserved_ = false;
};

}  // namespace vkr
