#pragma once

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace vkr {

inline constexpr float kPi = 3.14159265359F;

// Right-handed perspective for Vulkan clips: depth [0, 1] via
// perspectiveRH_ZO, plus the Y flip Vulkan's framebuffer orientation needs.
inline auto MatPerspective(float fov_y, float aspect, float znear, float zfar) -> glm::mat4 {
  glm::mat4 proj = glm::perspectiveRH_ZO(fov_y, aspect, znear, zfar);
  proj[1][1] *= -1.0F;
  return proj;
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

}  // namespace vkr
