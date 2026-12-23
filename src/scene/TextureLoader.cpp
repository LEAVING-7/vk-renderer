#include "scene/TextureLoader.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <utility>

#include "vkw/Common.hpp"
#include "vkw/DebugUtils.hpp"

#include <ktx.h>
#include <spng.h>

namespace vkr {
namespace {

auto ReadFileBytes(const std::string &path) -> std::vector<std::byte> {
  std::FILE *file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    return {};
  }
  std::fseek(file, 0, SEEK_END);
  const long size = std::ftell(file);
  std::fseek(file, 0, SEEK_SET);
  std::vector<std::byte> bytes;
  if (size > 0) {
    bytes.resize(static_cast<std::size_t>(size));
    if (std::fread(bytes.data(), 1, bytes.size(), file) != bytes.size()) {
      bytes.clear();
    }
  }
  std::fclose(file);
  return bytes;
}

// Decodes a PNG held in memory to tightly packed RGBA8 via libspng. Returns
// an empty span when the input is not a decodable PNG.
auto DecodePng(std::span<const std::byte> encoded, std::uint32_t &width, std::uint32_t &height)
    -> std::vector<std::byte> {
  spng_ctx *ctx = spng_ctx_new(0);
  if (ctx == nullptr) {
    return {};
  }
  std::size_t decoded_size = 0;
  if (spng_set_png_buffer(ctx, encoded.data(), encoded.size()) != SPNG_OK
      || spng_decoded_image_size(ctx, SPNG_FMT_RGBA8, &decoded_size) != SPNG_OK) {
    spng_ctx_free(ctx);
    return {};
  }
  spng_ihdr ihdr{};
  if (spng_get_ihdr(ctx, &ihdr) != SPNG_OK) {
    spng_ctx_free(ctx);
    return {};
  }
  std::vector<std::byte> pixels(static_cast<std::size_t>(ihdr.width) * ihdr.height * 4U);
  const int result = spng_decode_image(ctx, pixels.data(), pixels.size(), SPNG_FMT_RGBA8, 0);
  spng_ctx_free(ctx);
  if (result != SPNG_OK) {
    return {};
  }
  width = ihdr.width;
  height = ihdr.height;
  return pixels;
}

auto IsPng(std::span<const std::byte> encoded) -> bool {
  static constexpr std::array<std::byte, 8> kSignature = {
      std::byte{0x89}, std::byte{'P'},  std::byte{'N'},  std::byte{'G'},
      std::byte{0x0D}, std::byte{0x0A}, std::byte{0x1A}, std::byte{0x0A},
  };
  return encoded.size() >= kSignature.size()
         && std::equal(kSignature.begin(), kSignature.end(), encoded.begin());
}

auto IsKtx2(std::span<const std::byte> encoded) -> bool {
  // KTX 2.0 identifier: 0xAB 'KTX' ' ' '2' '0' 0xBB CR LF 0x1A LF
  // (guillemets are single Latin-1 bytes, not ASCII '<' / '>').
  static constexpr std::array<std::byte, 12> kIdentifier = {
      std::byte{0xAB}, std::byte{'K'},  std::byte{'T'},  std::byte{'X'},
      std::byte{' '},  std::byte{'2'},  std::byte{'0'},  std::byte{0xBB},
      std::byte{0x0D}, std::byte{0x0A}, std::byte{0x1A}, std::byte{0x0A},
  };
  return encoded.size() >= kIdentifier.size()
         && std::equal(kIdentifier.begin(), kIdentifier.end(), encoded.begin());
}

// Swaps between the R8G8B8A8_UNORM / _SRGB pair so a KTX2 file encoded for
// the opposite color interpretation keeps the bytes the material expects.
auto AdjustSrgbVariant(VkFormat format, bool srgb_hint) -> VkFormat {
  if (srgb_hint && format == VK_FORMAT_R8G8B8A8_UNORM) {
    return VK_FORMAT_R8G8B8A8_SRGB;
  }
  if (!srgb_hint && format == VK_FORMAT_R8G8B8A8_SRGB) {
    return VK_FORMAT_R8G8B8A8_UNORM;
  }
  return format;
}

auto LoadKtx2(std::span<const std::byte> encoded, bool srgb_hint, const std::string &source_name)
    -> std::unique_ptr<TextureData> {
  ktxTexture2 *texture = nullptr;
  KTX_error_code result = ktxTexture2_CreateFromMemory(
      reinterpret_cast<const ktx_uint8_t *>(encoded.data()), encoded.size(),
      KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &texture);
  if (result != KTX_SUCCESS || texture == nullptr) {
    vkr::log::Error("KTX2 decode failed for '{}' (libktx error {})", source_name,
                     static_cast<int>(result));
    return nullptr;
  }
  // BasisU payloads carry no VkFormat; transcode them to plain RGBA8.
  const bool basisu = texture->vkFormat == VK_FORMAT_UNDEFINED;
  if (basisu) {
    result = ktxTexture2_TranscodeBasis(texture, KTX_TTF_RGBA32, 0);
    if (result != KTX_SUCCESS) {
      vkr::log::Error("KTX2 BasisU transcode failed for '{}' (libktx error {})", source_name,
                       static_cast<int>(result));
      ktxTexture_Destroy(ktxTexture(texture));
      return nullptr;
    }
  }

  auto data = std::make_unique<TextureData>();
  data->width = texture->baseWidth;
  data->height = texture->baseHeight;
  data->compressed = !basisu && texture->isCompressed != 0;
  data->srgb = srgb_hint;
  data->format = basisu ? (srgb_hint ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM)
                        : AdjustSrgbVariant(static_cast<VkFormat>(texture->vkFormat), srgb_hint);
  const ktx_uint32_t mip_levels = texture->numLevels == 0 ? 1 : texture->numLevels;
  const auto *level_data =
      reinterpret_cast<const std::byte *>(ktxTexture_GetData(ktxTexture(texture)));
  std::size_t offset = 0;
  // Level payloads are stored contiguously from the level-0 pointer.
  for (ktx_uint32_t level = 0; level < mip_levels; ++level) {
    const std::size_t level_size = ktxTexture_GetImageSize(ktxTexture(texture), level);
    if (level_data == nullptr || level_size == 0) {
      ktxTexture_Destroy(ktxTexture(texture));
      vkr::log::Error("KTX2 texture '{}' mip level {} is empty", source_name, level);
      return nullptr;
    }
    data->levels.emplace_back(level_data + offset, level_data + offset + level_size);
    offset += level_size;
  }
  ktxTexture_Destroy(ktxTexture(texture));
  if (data->format == VK_FORMAT_UNDEFINED || data->levels.empty()) {
    vkr::log::Error("KTX2 texture '{}' has no usable Vulkan format", source_name);
    return nullptr;
  }
  return data;
}

}  // namespace

auto LoadTextureData(std::span<const std::byte> encoded, bool srgb_hint,
                     const std::string &source_name) -> std::unique_ptr<TextureData> {
  if (IsPng(encoded)) {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::byte> pixels = DecodePng(encoded, width, height);
    if (pixels.empty()) {
      vkr::log::Error("PNG decode failed for '{}'", source_name);
      return nullptr;
    }
    auto data = std::make_unique<TextureData>();
    data->width = width;
    data->height = height;
    data->srgb = srgb_hint;
    data->compressed = false;
    data->format = srgb_hint ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    data->levels.push_back(std::move(pixels));
    return data;
  }
  if (IsKtx2(encoded)) {
    return LoadKtx2(encoded, srgb_hint, source_name);
  }
  vkr::log::Error("unsupported texture encoding for '{}' (expected PNG or KTX2)", source_name);
  return nullptr;
}

auto MakeProceduralEnvironment(std::uint32_t width, std::uint32_t height) -> TextureData {
  TextureData data;
  data.format = VK_FORMAT_R8G8B8A8_SRGB;
  data.width = width;
  data.height = height;
  data.srgb = true;
  data.compressed = false;
  std::vector<std::byte> &level =
      data.levels.emplace_back(static_cast<std::size_t>(width) * height * 4U);
  constexpr float kPi = 3.14159265359F;
  const auto smoothstep = [](float edge0, float edge1, float x) -> float {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
  };
  // Studio gradient in sRGB byte space: cool zenith, warm bright horizon,
  // dark ground bounce.
  const std::array<float, 3> zenith = {0.36F, 0.47F, 0.66F};
  const std::array<float, 3> horizon = {0.80F, 0.78F, 0.74F};
  const std::array<float, 3> ground = {0.26F, 0.24F, 0.20F};
  for (std::uint32_t y = 0; y < height; ++y) {
    const float v = height > 1 ? static_cast<float>(y) / static_cast<float>(height - 1) : 0.5F;
    const float dir_y = std::cos(v * kPi);  // +1 zenith .. -1 nadir
    std::array<float, 3> color{};
    for (int channel = 0; channel < 3; ++channel) {
      color[channel] =
          dir_y >= 0.0F
              ? horizon[channel]
                    + (zenith[channel] - horizon[channel]) * smoothstep(0.0F, 0.6F, dir_y)
              : horizon[channel]
                    + (ground[channel] - horizon[channel]) * smoothstep(0.0F, 0.6F, -dir_y);
    }
    const float glow = std::pow(std::max(0.0F, 1.0F - std::abs(dir_y)), 8.0F) * 0.12F;
    for (std::uint32_t x = 0; x < width; ++x) {
      // Azimuthal variation (studio softboxes rather than a uniform horizon
      // band): brighter toward one side, dimmer opposite, so glossy
      // reflections break up instead of washing out flat panels. The
      // azimuth convention matches EnvUV in the shader (u = atan2(z,x)/2pi).
      const float azimuth =
          (width > 1 ? static_cast<float>(x) / static_cast<float>(width - 1) : 0.5F) * 2.0F * kPi;
      const float lobe = 0.7F + 0.3F * std::pow(0.5F + 0.5F * std::cos(azimuth - 0.7F), 2.0F);
      std::byte *texel = &level[(static_cast<std::size_t>(y) * width + x) * 4U];
      for (int channel = 0; channel < 3; ++channel) {
        const float value =
            std::clamp((color[channel] + horizon[channel] * glow) * lobe, 0.0F, 1.0F);
        texel[channel] = static_cast<std::byte>(static_cast<unsigned>(value * 255.0F + 0.5F));
      }
      texel[3] = std::byte{255};
    }
  }
  return data;
}

auto LoadTextureFile(const std::string &path, bool srgb_hint) -> std::unique_ptr<TextureData> {
  const std::vector<std::byte> encoded = ReadFileBytes(path);
  if (encoded.empty()) {
    vkr::log::Error("failed to read texture file '{}'", path);
    return nullptr;
  }
  return LoadTextureData(encoded, srgb_hint, path);
}

}  // namespace vkr
