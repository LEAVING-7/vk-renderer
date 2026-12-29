#pragma once

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vkr {

inline constexpr float kPi = 3.14159265359F;

// Right-handed perspective for Vulkan clips: depth [0, 1] via
// perspectiveRH_ZO, plus the Y flip Vulkan's framebuffer orientation needs.
inline auto MatPerspective(float fov_y, float aspect, float znear, float zfar) -> glm::mat4 {
  glm::mat4 proj = glm::perspectiveRH_ZO(fov_y, aspect, znear, zfar);
  proj[1][1] *= -1.0F;
  return proj;
}

// Orientation whose local -Z axis points along `forward` (cameras and spot
// lights use this forward convention).
inline auto QuatLookAlong(const glm::vec3 &forward,
                          const glm::vec3 &up = glm::vec3(0.0F, 1.0F, 0.0F)) -> glm::quat {
  glm::vec3 f = forward;
  const float length = glm::length(f);
  f = length > 1e-6F ? f / length : glm::vec3(0.0F, 0.0F, -1.0F);
  glm::vec3 up_use = up;
  const float up_length = glm::length(up_use);
  up_use = up_length > 1e-6F ? up_use / up_length : glm::vec3(0.0F, 1.0F, 0.0F);
  if (std::abs(glm::dot(f, up_use)) > 0.999F) {
    up_use = std::abs(f.y) < 0.999F ? glm::vec3(0.0F, 1.0F, 0.0F) : glm::vec3(1.0F, 0.0F, 0.0F);
  }
  const glm::vec3 right = glm::normalize(glm::cross(f, up_use));
  const glm::vec3 real_up = glm::cross(right, f);
  const glm::mat3 basis(right, real_up, -f);
  return glm::normalize(glm::quat_cast(basis));
}

// Eye position for the orbit camera (spherical angles around the target).
inline auto OrbitEye(const glm::vec3 &target, float azimuth, float polar, float distance)
    -> glm::vec3 {
  const float sin_polar = std::sin(polar);
  return target
         + distance
               * glm::vec3(sin_polar * std::sin(azimuth), std::cos(polar),
                           sin_polar * std::cos(azimuth));
}

// FPS camera basis: yaw 0 looks along -Z, positive yaw turns right, positive
// pitch looks up. Right stays horizontal so strafing never rolls the camera.
inline auto FpsForward(float yaw, float pitch) -> glm::vec3 {
  const float cos_pitch = std::cos(pitch);
  return glm::vec3(std::sin(yaw) * cos_pitch, std::sin(pitch), -std::cos(yaw) * cos_pitch);
}

inline auto FpsRight(float yaw) -> glm::vec3 {
  return glm::vec3(std::cos(yaw), 0.0F, std::sin(yaw));
}

// Normal matrix for a world matrix (transpose of inverse), falling back to
// the raw upper 3x3 for singular transforms.
inline auto NormalMatrix(const glm::mat4 &world) -> glm::mat4 {
  const glm::mat3 upper(world);
  const glm::mat3 normal =
      glm::determinant(upper) != 0.0F ? glm::transpose(glm::inverse(upper)) : upper;
  return glm::mat4(normal);
}

// View-frustum planes extracted from a view-projection matrix (Vulkan clip
// convention: z in [0, w], so the near plane is row 2). Planes are
// normalized; a sphere is outside when its signed distance to any plane is
// below -radius.
struct Frustum {
  glm::vec4 planes[6]{};

  static auto FromViewProj(const glm::mat4 &view_proj) -> Frustum {
    Frustum frustum;
    const auto row = [&view_proj](int index) -> glm::vec4 {
      return glm::vec4(view_proj[0][index], view_proj[1][index], view_proj[2][index],
                       view_proj[3][index]);
    };
    frustum.planes[0] = row(3) + row(0);  // left
    frustum.planes[1] = row(3) - row(0);  // right
    frustum.planes[2] = row(3) + row(1);  // bottom
    frustum.planes[3] = row(3) - row(1);  // top
    frustum.planes[4] = row(2);           // near (Vulkan z >= 0)
    frustum.planes[5] = row(3) - row(2);  // far
    for (glm::vec4 &plane : frustum.planes) {
      const float length = glm::length(glm::vec3(plane));
      if (length > 0.0F) {
        plane /= length;
      }
    }
    return frustum;
  }

  [[nodiscard]]
  auto Intersects(const glm::vec3 &center, float radius) const -> bool {
    for (const glm::vec4 &plane : planes) {
      if (glm::dot(glm::vec3(plane), center) + plane.w < -radius) {
        return false;
      }
    }
    return true;
  }
};

}  // namespace vkr
