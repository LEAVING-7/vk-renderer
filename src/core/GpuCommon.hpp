#pragma once

#include <cstdint>

#include "vkw/Allocator.hpp"

#include <volk.h>

namespace vkr {

// Depth format shared by the GBuffer depth attachment and the shadow map.
inline constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
// Shadow map resolution; must match the PCF texel setup in the lighting and
// forward-transparent fragment shaders.
inline constexpr std::uint32_t kShadowMapSize = 2048;

// Deferred framebuffer formats (set 1 pass resources). The three float
// attachments carry albedo/metallic, normal/roughness and
// emissive/clearcoat; the uint attachment carries the material index the
// lighting pass uses to fetch the rest of the material from the SSBO.
inline constexpr VkFormat kGBufferFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
inline constexpr VkFormat kGBufferMaterialIdFormat = VK_FORMAT_R32_UINT;
inline constexpr std::uint32_t kGBufferCount = 4;
// Linear HDR radiance accumulated by the lighting + transparent passes and
// tonemapped to the swapchain by the final pass.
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
