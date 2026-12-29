#include "render/ShadowCascades.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "gpu/GpuCommon.hpp"

#include <glm/gtc/matrix_transform.hpp>

namespace vkr {
namespace {

auto Unproject(const glm::mat4 &inv_view_proj, float x, float y, float z) -> glm::vec3 {
  const glm::vec4 world = inv_view_proj * glm::vec4(x, y, z, 1.0F);
  return glm::vec3(world / world.w);
}

}  // namespace

auto FitShadowCascades(const glm::mat4 &view, const glm::mat4 &proj, const glm::vec3 &eye,
                       const glm::vec3 &light_dir, float near_plane, float far_plane,
                       bool has_bounds, const glm::vec3 &fit_min, const glm::vec3 &fit_max)
    -> ShadowCascades {
  ShadowCascades out;
  near_plane = std::max(near_plane, 0.01F);
  far_plane = std::max(far_plane, near_plane + 0.1F);
  float shadow_far = far_plane;
  if (has_bounds) {
    float max_dist = 0.0F;
    for (int corner = 0; corner < 8; ++corner) {
      const glm::vec3 p((corner & 1) != 0 ? fit_max.x : fit_min.x,
                        (corner & 2) != 0 ? fit_max.y : fit_min.y,
                        (corner & 4) != 0 ? fit_max.z : fit_min.z);
      max_dist = std::max(max_dist, glm::length(p - eye));
    }
    shadow_far = std::clamp(max_dist + 0.5F, near_plane + 0.1F, far_plane);
  }
  out.far_distance = shadow_far;

  constexpr float kLambda = 0.7F;
  const float ratio = shadow_far / near_plane;
  for (int i = 1; i <= 3; ++i) {
    const float p = static_cast<float>(i) / 3.0F;
    const float log_split = near_plane * std::pow(ratio, p);
    const float linear_split = near_plane + (shadow_far - near_plane) * p;
    out.splits[static_cast<std::size_t>(i - 1)] =
        kLambda * log_split + (1.0F - kLambda) * linear_split;
  }
  out.splits[0] = std::max(out.splits[0], near_plane + 0.05F);
  out.splits[1] = std::max(out.splits[1], out.splits[0] + 0.05F);
  out.splits[2] = shadow_far;

  const glm::mat4 inv_view_proj = glm::inverse(proj * view);
  const std::array<glm::vec2, 4> ndc_corners = {glm::vec2(-1.0F, -1.0F), glm::vec2(1.0F, -1.0F),
                                                glm::vec2(1.0F, 1.0F), glm::vec2(-1.0F, 1.0F)};
  const float light_len = glm::length(light_dir);
  const glm::vec3 light = light_len > 0.0F ? light_dir / light_len : glm::vec3(0.0F, 1.0F, 0.0F);

  for (std::size_t cascade = 0; cascade < 3; ++cascade) {
    const float split_near = cascade == 0 ? near_plane : out.splits[cascade - 1];
    const float split_far = out.splits[cascade];
    std::array<glm::vec3, 8> corners{};
    for (std::size_t i = 0; i < 4; ++i) {
      const glm::vec3 far_world =
          Unproject(inv_view_proj, ndc_corners[i].x, ndc_corners[i].y, 1.0F);
      const glm::vec3 far_view = glm::vec3(view * glm::vec4(far_world, 1.0F));
      const float ray_depth = std::max(-far_view.z, 1e-4F);
      const glm::vec3 ray = (far_world - eye) / ray_depth;
      corners[i] = eye + ray * split_near;
      corners[i + 4] = eye + ray * split_far;
    }
    glm::vec3 center(0.0F);
    for (const glm::vec3 &corner : corners) {
      center += corner;
    }
    center /= 8.0F;
    float radius = 0.0F;
    for (const glm::vec3 &corner : corners) {
      radius = std::max(radius, glm::length(corner - center));
    }
    radius = std::max(radius, 0.1F);

    const glm::vec3 light_pos = center + light * (radius * 2.0F + 1.0F);
    const glm::vec3 light_up =
        std::abs(light.y) > 0.99F ? glm::vec3(0.0F, 0.0F, 1.0F) : glm::vec3(0.0F, 1.0F, 0.0F);
    const glm::mat4 light_view = glm::lookAtRH(light_pos, center, light_up);
    float min_x = 0.0F;
    float max_x = 0.0F;
    float min_y = 0.0F;
    float max_y = 0.0F;
    float min_z = 0.0F;
    float max_z = 0.0F;
    for (std::size_t i = 0; i < corners.size(); ++i) {
      const glm::vec4 p = light_view * glm::vec4(corners[i], 1.0F);
      if (i == 0) {
        min_x = max_x = p.x;
        min_y = max_y = p.y;
        min_z = max_z = p.z;
      } else {
        min_x = std::min(min_x, p.x);
        max_x = std::max(max_x, p.x);
        min_y = std::min(min_y, p.y);
        max_y = std::max(max_y, p.y);
        min_z = std::min(min_z, p.z);
        max_z = std::max(max_z, p.z);
      }
    }
    // Texel snapping: expand bounds symmetrically around the center to whole
    // texels so shadow edges do not shimmer as the camera moves.
    const float map_size = static_cast<float>(kShadowMapSize);
    const float texel = std::max(max_x - min_x, max_y - min_y) / map_size;
    const float center_x = (min_x + max_x) * 0.5F;
    const float center_y = (min_y + max_y) * 0.5F;
    const float half_extent = std::max(max_x - min_x, max_y - min_y) * 0.5F;
    const float snapped_half = std::ceil(half_extent / texel) * texel;
    min_x = center_x - snapped_half;
    max_x = center_x + snapped_half;
    min_y = center_y - snapped_half;
    max_y = center_y + snapped_half;
    // Snap the center to the shadow texel grid as well.
    const float snap_x = std::round(center_x / texel) * texel - center_x;
    const float snap_y = std::round(center_y / texel) * texel - center_y;
    min_x += snap_x;
    max_x += snap_x;
    min_y += snap_y;
    max_y += snap_y;

    // Extend the near plane to cover the scene bounds so casters outside the
    // camera slice but between the light and the slice are not clipped.
    if (has_bounds) {
      for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 p((corner & 1) != 0 ? fit_max.x : fit_min.x,
                          (corner & 2) != 0 ? fit_max.y : fit_min.y,
                          (corner & 4) != 0 ? fit_max.z : fit_min.z);
        max_z = std::max(max_z, (light_view * glm::vec4(p, 1.0F)).z);
      }
    }
    const float near_plane_shadow = -max_z;  // may be negative to include casters
    const float far_plane_shadow = std::max(-min_z, near_plane_shadow + 0.01F);
    glm::mat4 light_proj =
        glm::orthoRH_ZO(min_x, max_x, min_y, max_y, near_plane_shadow, far_plane_shadow);
    // Vulkan Y flip: negate the whole clip-space Y row. Negating only the
    // scale would leave the off-center translation term unflipped and push
    // cascade corners outside NDC [-1, 1].
    for (int column = 0; column < 4; ++column) {
      light_proj[column][1] *= -1.0F;
    }
    out.light_view_proj[cascade] = light_proj * light_view;
    out.frusta[cascade] = Frustum::FromViewProj(out.light_view_proj[cascade]);
    out.texel_world[cascade] = (2.0F * snapped_half) / map_size;
  }
  return out;
}

}  // namespace vkr
