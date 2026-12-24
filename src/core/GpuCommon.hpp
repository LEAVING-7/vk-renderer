#pragma once

#include <cstdint>

#include "vkw/Allocator.hpp"

#include <volk.h>

namespace vkr {

// Depth format shared by the GBuffer depth attachment and shadow cascades.
inline constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
// Cascaded directional shadow map: 3 array layers, one per cascade.
inline constexpr std::uint32_t kShadowCascadeCount = 3;
inline constexpr std::uint32_t kShadowMapSize = 2048;

// Compact deferred GBuffer (20 bytes per pixel + depth):
//   RT0 R8G8B8A8_SRGB    base color rgb, material AO
//   RT1 A2B10G10R10_UNORM oct normal xy, roughness, 2-bit material flags
//   RT2 R8G8B8A8_UNORM   metallic, clearcoat, clearcoat roughness, scalar F0
//   RT3 B10G11R11_UFLOAT emissive rgb
inline constexpr VkFormat kGBufferAlbedoFormat = VK_FORMAT_R8G8B8A8_SRGB;
inline constexpr VkFormat kGBufferNormalFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
inline constexpr VkFormat kGBufferSurfaceFormat = VK_FORMAT_R8G8B8A8_UNORM;
inline constexpr VkFormat kGBufferEmissiveFormat = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
inline constexpr std::uint32_t kGBufferCount = 4;
// Linear HDR radiance accumulated by lighting + transparent passes.
inline constexpr VkFormat kHdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

// Host-visible buffer description for staging and uniform data (persistently
// mapped, sequential write).
inline auto HostBufferDesc(VkDeviceSize size, VkBufferUsageFlags2 usage) -> vkw::BufferDesc {
  return vkw::BufferDesc{
      .size = size,
      .usage = usage,
      .memory_usage = VMA_MEMORY_USAGE_CPU_ONLY,
      .flags =
          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT,
  };
}

}  // namespace vkr
