#pragma once

#include <array>

#include "core/MathUtil.hpp"

#include <glm/glm.hpp>

namespace vkr {

struct ShadowCascades {
  std::array<glm::mat4, 3> light_view_proj{};
  std::array<Frustum, 3> frusta{};
  std::array<float, 3> splits{};
  std::array<float, 3> texel_world{};
  float far_distance = 0.0F;
};

// Fits three texel-snapped directional light cascades over the camera frustum,
// limited to the scene fit bounds to keep shadow resolution concentrated on
// the visible model.
auto FitShadowCascades(const glm::mat4 &view, const glm::mat4 &proj, const glm::vec3 &eye,
                       const glm::vec3 &light_dir, float near_plane, float far_plane,
                       bool has_bounds, const glm::vec3 &fit_min, const glm::vec3 &fit_max)
    -> ShadowCascades;

}  // namespace vkr
