#pragma once

#include <array>

#include "asset/TextureLoader.hpp"

#include <glm/glm.hpp>

namespace vkr {

// CPU-side environment source: the procedural equirectangular studio image
// plus its order-2 spherical-harmonics irradiance coefficients.
struct EnvironmentData {
  TextureData equirect;
  // Order-2 SH (9 coefficients, RGB in xyz) in the standard real basis:
  // Y0, Y1(y), Y2(z), Y3(x), Y4(xy), Y5(yz), Y6(3z^2-1), Y7(xz), Y8(x^2-y^2).
  std::array<glm::vec4, 9> sh{};
};

// Generates the procedural environment and projects its radiance onto SH9.
auto BuildEnvironmentData() -> EnvironmentData;

}  // namespace vkr
