#include "asset/EnvironmentBaker.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace vkr {
namespace {

constexpr float kPi = 3.14159265359F;

auto SrgbToLinear(float value) -> float {
  return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

auto ShBasis(const glm::vec3 &d) -> std::array<float, 9> {
  const float x = d.x;
  const float y = d.y;
  const float z = d.z;
  return {
      0.282095F,
      0.488603F * y,
      0.488603F * z,
      0.488603F * x,
      1.092548F * x * y,
      1.092548F * y * z,
      0.315392F * (3.0F * z * z - 1.0F),
      1.092548F * x * z,
      0.546274F * (x * x - y * y),
  };
}

}  // namespace

auto BuildEnvironmentData() -> EnvironmentData {
  EnvironmentData data;
  data.equirect = MakeProceduralEnvironment(256, 128);
  const auto &pixels = data.equirect.owned_pixels;
  const std::uint32_t width = data.equirect.width;
  const std::uint32_t height = data.equirect.height;
  if (width == 0 || height == 0 || pixels.size() < static_cast<std::size_t>(width) * height * 4U) {
    return data;
  }
  const float d_phi = 2.0F * kPi / static_cast<float>(width);
  const float d_theta = kPi / static_cast<float>(height);
  for (std::uint32_t y = 0; y < height; ++y) {
    const float v = (static_cast<float>(y) + 0.5F) / static_cast<float>(height);
    const float theta = v * kPi;
    const float sin_theta = std::sin(theta);
    const float cos_theta = std::cos(theta);
    const float solid_angle = sin_theta * d_theta * d_phi;
    if (!(solid_angle > 0.0F)) {
      continue;
    }
    for (std::uint32_t x = 0; x < width; ++x) {
      const float u = (static_cast<float>(x) + 0.5F) / static_cast<float>(width);
      const float phi = (u - 0.5F) * 2.0F * kPi;
      const glm::vec3 dir(sin_theta * std::cos(phi), cos_theta, sin_theta * std::sin(phi));
      const std::byte *texel = &pixels[(static_cast<std::size_t>(y) * width + x) * 4U];
      const float r =
          SrgbToLinear(static_cast<float>(std::to_integer<unsigned>(texel[0])) / 255.0F);
      const float g =
          SrgbToLinear(static_cast<float>(std::to_integer<unsigned>(texel[1])) / 255.0F);
      const float b =
          SrgbToLinear(static_cast<float>(std::to_integer<unsigned>(texel[2])) / 255.0F);
      const auto basis = ShBasis(dir);
      const float weight = solid_angle;
      for (std::size_t i = 0; i < basis.size(); ++i) {
        const float w = basis[i] * weight;
        data.sh[i].x += r * w;
        data.sh[i].y += g * w;
        data.sh[i].z += b * w;
      }
    }
  }
  return data;
}

}  // namespace vkr
