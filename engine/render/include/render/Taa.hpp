#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace vkr {

// Number of distinct sub-pixel jitter samples in one TAA cycle.
inline constexpr std::uint32_t kTaaSampleCount = 16;

// Radical inverse in `base` (Halton sequence element `index`).
inline auto Halton(std::uint32_t index, std::uint32_t base) -> float {
  float result = 0.0F;
  float fraction = 1.0F;
  while (index > 0) {
    fraction /= static_cast<float>(base);
    result += fraction * static_cast<float>(index % base);
    index /= base;
  }
  return result;
}

// Sub-pixel projection jitter in pixels, centered in [-0.5, 0.5] per axis.
inline auto TaaJitterPixels(std::uint32_t sample_index) -> glm::vec2 {
  const std::uint32_t index = sample_index % kTaaSampleCount + 1U;
  return glm::vec2(Halton(index, 2U) - 0.5F, Halton(index, 3U) - 0.5F);
}

// Offsets a Vulkan projection matrix so NDC moves by `jitter_px` pixels at the
// given render extent (used to distribute TAA samples across the pixel).
inline auto ApplyProjectionJitter(const glm::mat4 &projection, const glm::vec2 &jitter_px,
                                  float width, float height) -> glm::mat4 {
  glm::mat4 jittered = projection;
  const float scale_x = width > 0.0F ? 2.0F / width : 0.0F;
  const float scale_y = height > 0.0F ? 2.0F / height : 0.0F;
  jittered[2][0] += jitter_px.x * scale_x * projection[2][3];
  jittered[2][1] += jitter_px.y * scale_y * projection[2][3];
  return jittered;
}

}  // namespace vkr
