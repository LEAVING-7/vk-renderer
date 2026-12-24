#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <volk.h>

namespace vkr {

// CPU-side decoded texture, ready for an upload. `levels` are views of each
// mip level (mip 0 first); for block-compressed formats the views are raw
// compressed blocks in KTX2 level order. They reference either `owned_pixels`
// (PNG decode / procedural data) or `storage` (the live libktx texture), so no
// extra copy into per-level vectors is needed.
struct TextureData {
  VkFormat format = VK_FORMAT_UNDEFINED;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  bool srgb = false;
  bool compressed = false;
  std::vector<std::span<const std::byte>> levels;
  // Backing storage for single-level decoded/generated images.
  std::vector<std::byte> owned_pixels;
  // Opaque owner for externally backed level views (KTX2 texture object).
  std::shared_ptr<void> storage;

  TextureData() = default;
  TextureData(const TextureData &) = delete;
  auto operator=(const TextureData &) -> TextureData & = delete;
  TextureData(TextureData &&) noexcept = default;
  auto operator=(TextureData &&) noexcept -> TextureData & = default;

  [[nodiscard]]
  auto MipLevels() const -> std::uint32_t {
    return static_cast<std::uint32_t>(levels.size());
  }
};

// Decodes encoded image bytes into TextureData. PNG is decoded to RGBA8 with
// libspng (single mip level; mipmaps are generated on the GPU at upload).
// KTX2 is read with libktx: uncompressed and block-compressed formats keep
// their file VkFormat and all stored mip levels, while BasisU (KHR_texture_
// basisu) payloads are transcoded to RGBA8. `srgb_hint` selects the sRGB
// variant for PNG/uncompressed RGBA8 data (glTF base-color/emissive textures
// are sRGB, metallic-roughness/normal textures are linear). Returns nullptr
// and reports through vkr::log::Error on failure; `source_name` only labels
// diagnostics.
auto LoadTextureData(std::span<const std::byte> encoded, bool srgb_hint,
                     const std::string &source_name) -> std::unique_ptr<TextureData>;

// Reads `path` and decodes it with LoadTextureData.
auto LoadTextureFile(const std::string &path, bool srgb_hint) -> std::unique_ptr<TextureData>;

// Synthesizes a small equirectangular studio environment (gradient sky,
// bright horizon band, dark ground bounce) as sRGB RGBA8 with a single mip
// level (mips are generated at GPU upload). Used for image-based
// ambient/specular lighting without external HDR assets. The renderer
// samples it at lod 0..7 for a 256x128 generation, so keep the size fixed.
auto MakeProceduralEnvironment(std::uint32_t width, std::uint32_t height) -> TextureData;

}  // namespace vkr
