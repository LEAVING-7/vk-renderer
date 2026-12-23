#include "camera/CameraController.hpp"

#include <algorithm>
#include <cmath>

#include "core/MathUtil.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace vkr {

void CameraController::InitFromScene(const GltfScene &scene) {
  const glm::vec3 fit_min(scene.fit_min[0], scene.fit_min[1], scene.fit_min[2]);
  const glm::vec3 fit_max(scene.fit_max[0], scene.fit_max[1], scene.fit_max[2]);
  const glm::vec3 center = (fit_min + fit_max) * 0.5F;
  float radius = glm::length(fit_max - fit_min) * 0.5F;
  if (!(radius > 0.0F) || !std::isfinite(radius)) {
    radius = 1.0F;
  }
  if (scene.camera.valid) {
    const float *m = scene.camera.world_matrix;
    const glm::vec3 position(m[12], m[13], m[14]);
    glm::vec3 forward(-m[8], -m[9], -m[10]);
    forward =
        glm::dot(forward, forward) > 0.0F ? glm::normalize(forward) : glm::vec3(0.0F, 0.0F, -1.0F);
    float distance_along = glm::dot(center - position, forward);
    if (!(distance_along > radius * 0.05F)) {
      distance_along = radius * 2.0F;
    }
    const glm::vec3 target = position + forward * distance_along;
    camera_.target[0] = target.x;
    camera_.target[1] = target.y;
    camera_.target[2] = target.z;
    const glm::vec3 offset = position - target;
    camera_.distance = std::max(glm::length(offset), 0.01F);
    const float cos_polar = std::clamp(offset.y / camera_.distance, -1.0F, 1.0F);
    camera_.polar = std::acos(cos_polar);
    camera_.azimuth = std::atan2(offset.x, offset.z);
    camera_.fov_y = scene.camera.yfov;
    camera_.znear = std::max(scene.camera.znear, 0.001F);
    camera_.zfar = std::max(scene.camera.zfar, camera_.znear * 10.0F);
  } else {
    camera_.target[0] = center.x;
    camera_.target[1] = center.y;
    camera_.target[2] = center.z;
    camera_.azimuth = 0.8F;
    camera_.polar = 1.05F;
    camera_.fov_y = 0.628F;
    camera_.distance = radius / std::tan(camera_.fov_y * 0.5F) * 1.05F;
    camera_.znear = std::max(camera_.distance * 0.001F, 0.01F);
    camera_.zfar = camera_.distance + radius * 10.0F;
  }
  // Seed the FPS representation from the orbit view so switching modes (or
  // starting in FPS via --fps) preserves the authored framing.
  {
    const glm::vec3 target(camera_.target[0], camera_.target[1], camera_.target[2]);
    const glm::vec3 eye = OrbitEye(target, camera_.azimuth, camera_.polar, camera_.distance);
    camera_.position[0] = eye.x;
    camera_.position[1] = eye.y;
    camera_.position[2] = eye.z;
    glm::vec3 forward = target - eye;
    forward =
        glm::dot(forward, forward) > 0.0F ? glm::normalize(forward) : glm::vec3(0.0F, 0.0F, -1.0F);
    camera_.pitch = std::asin(std::clamp(forward.y, -1.0F, 1.0F));
    camera_.yaw = std::atan2(forward.x, -forward.z);
  }
  initial_view_.target[0] = camera_.target[0];
  initial_view_.target[1] = camera_.target[1];
  initial_view_.target[2] = camera_.target[2];
  initial_view_.azimuth = camera_.azimuth;
  initial_view_.polar = camera_.polar;
  initial_view_.distance = camera_.distance;
}

void CameraController::ResetView() {
  camera_.mode = CameraMode::kOrbit;
  camera_.target[0] = initial_view_.target[0];
  camera_.target[1] = initial_view_.target[1];
  camera_.target[2] = initial_view_.target[2];
  camera_.azimuth = initial_view_.azimuth;
  camera_.polar = initial_view_.polar;
  camera_.distance = initial_view_.distance;
}

void CameraController::FrameModel(const GltfScene &scene, float aspect) {
  if (!scene.has_bounds) {
    return;
  }
  if (camera_.mode == CameraMode::kFps) {
    // Convert first so the current view direction becomes the orbit angles.
    SetMode(CameraMode::kOrbit);
  }
  const glm::vec3 fit_min(scene.fit_min[0], scene.fit_min[1], scene.fit_min[2]);
  const glm::vec3 fit_max(scene.fit_max[0], scene.fit_max[1], scene.fit_max[2]);
  const glm::vec3 center = (fit_min + fit_max) * 0.5F;
  float radius = glm::length(fit_max - fit_min) * 0.5F;
  if (!(radius > 0.0F) || !std::isfinite(radius)) {
    radius = 1.0F;
  }
  const float tan_half_fov = std::tan(camera_.fov_y * 0.5F);
  const float fit_tan = std::min(tan_half_fov, tan_half_fov * aspect);
  camera_.target[0] = center.x;
  camera_.target[1] = center.y;
  camera_.target[2] = center.z;
  camera_.distance = radius / std::max(fit_tan, 1e-4F) * 1.05F;
}

void CameraController::SetMode(CameraMode mode) {
  if (mode == camera_.mode) {
    return;
  }
  if (mode == CameraMode::kFps) {
    // Orbit -> FPS: keep the eye position and view direction.
    const glm::vec3 target(camera_.target[0], camera_.target[1], camera_.target[2]);
    const glm::vec3 eye = OrbitEye(target, camera_.azimuth, camera_.polar, camera_.distance);
    camera_.position[0] = eye.x;
    camera_.position[1] = eye.y;
    camera_.position[2] = eye.z;
    glm::vec3 forward = target - eye;
    forward =
        glm::dot(forward, forward) > 0.0F ? glm::normalize(forward) : glm::vec3(0.0F, 0.0F, -1.0F);
    camera_.pitch = std::asin(std::clamp(forward.y, -1.0F, 1.0F));
    camera_.yaw = std::atan2(forward.x, -forward.z);
  } else {
    // FPS -> Orbit: orbit the point straight ahead at the current distance.
    const glm::vec3 position(camera_.position[0], camera_.position[1], camera_.position[2]);
    const glm::vec3 forward = FpsForward(camera_.yaw, camera_.pitch);
    const float distance = std::max(camera_.distance, 0.05F);
    const glm::vec3 target = position + forward * distance;
    camera_.target[0] = target.x;
    camera_.target[1] = target.y;
    camera_.target[2] = target.z;
    const glm::vec3 offset = position - target;
    camera_.polar = std::acos(std::clamp(offset.y / distance, -1.0F, 1.0F));
    camera_.azimuth = std::atan2(offset.x, offset.z);
  }
  camera_.mode = mode;
}

void CameraController::Orbit(float delta_x, float delta_y) {
  camera_.azimuth -= delta_x * 0.005F;
  camera_.polar = std::clamp(camera_.polar - delta_y * 0.005F, 0.02F, kPi - 0.02F);
}

void CameraController::Pan(float delta_x, float delta_y) {
  const glm::vec3 target(camera_.target[0], camera_.target[1], camera_.target[2]);
  const glm::vec3 eye = OrbitEye(target, camera_.azimuth, camera_.polar, camera_.distance);
  const glm::vec3 forward = glm::normalize(target - eye);
  const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0.0F, 1.0F, 0.0F)));
  const glm::vec3 up = glm::cross(right, forward);
  const float scale = camera_.distance * 0.0016F;
  const glm::vec3 moved = target - right * delta_x * scale + up * delta_y * scale;
  camera_.target[0] = moved.x;
  camera_.target[1] = moved.y;
  camera_.target[2] = moved.z;
}

void CameraController::Look(float delta_x, float delta_y) {
  // Drag right/up turns right/up; yaw kept wrapped to [-pi, pi] and pitch
  // clamped away from the poles (lookAt up vector).
  camera_.yaw += delta_x * 0.0035F;
  camera_.yaw = std::atan2(std::sin(camera_.yaw), std::cos(camera_.yaw));
  camera_.pitch = std::clamp(camera_.pitch - delta_y * 0.0035F, -1.5533F, 1.5533F);
}

void CameraController::Zoom(float wheel_delta) {
  if (camera_.mode == CameraMode::kOrbit) {
    camera_.distance =
        std::clamp(camera_.distance * std::exp(-wheel_delta * 0.1F), 0.05F, 10000.0F);
  } else {
    camera_.move_speed =
        std::clamp(camera_.move_speed * std::exp(-wheel_delta * 0.1F), 0.1F, 500.0F);
  }
}

void CameraController::RotateAzimuth(float radians) { camera_.azimuth += radians; }

void CameraController::SetMoveKey(MoveKey key, bool down) {
  move_keys_[static_cast<std::size_t>(key)] = down;
}

void CameraController::ClearMoveKeys() { move_keys_.fill(false); }

void CameraController::UpdateFpsMovement(double delta_seconds) {
  if (camera_.mode != CameraMode::kFps || delta_seconds <= 0.0) {
    return;
  }
  const auto key = [this](MoveKey move_key) -> bool {
    return move_keys_[static_cast<std::size_t>(move_key)];
  };
  glm::vec3 velocity(0.0F);
  if (key(MoveKey::kForward)) {
    velocity += FpsForward(camera_.yaw, camera_.pitch);
  }
  if (key(MoveKey::kBack)) {
    velocity -= FpsForward(camera_.yaw, camera_.pitch);
  }
  if (key(MoveKey::kRight)) {
    velocity += FpsRight(camera_.yaw);
  }
  if (key(MoveKey::kLeft)) {
    velocity -= FpsRight(camera_.yaw);
  }
  if (key(MoveKey::kUp)) {
    velocity.y += 1.0F;
  }
  if (key(MoveKey::kDown)) {
    velocity.y -= 1.0F;
  }
  if (glm::dot(velocity, velocity) <= 0.0F) {
    return;
  }
  const float speed = camera_.move_speed * (key(MoveKey::kFast) ? 4.0F : 1.0F);
  const glm::vec3 position =
      glm::vec3(camera_.position[0], camera_.position[1], camera_.position[2])
      + glm::normalize(velocity) * (speed * static_cast<float>(delta_seconds));
  camera_.position[0] = position.x;
  camera_.position[1] = position.y;
  camera_.position[2] = position.z;
}

auto CameraController::EyePosition() const -> glm::vec3 {
  if (camera_.mode == CameraMode::kFps) {
    return glm::vec3(camera_.position[0], camera_.position[1], camera_.position[2]);
  }
  return OrbitEye(glm::vec3(camera_.target[0], camera_.target[1], camera_.target[2]),
                  camera_.azimuth, camera_.polar, camera_.distance);
}

auto CameraController::ViewMatrix() const -> glm::mat4 {
  const glm::vec3 eye = EyePosition();
  const glm::vec3 look_target =
      camera_.mode == CameraMode::kFps
          ? eye + FpsForward(camera_.yaw, camera_.pitch)
          : glm::vec3(camera_.target[0], camera_.target[1], camera_.target[2]);
  return glm::lookAtRH(eye, look_target, glm::vec3(0.0F, 1.0F, 0.0F));
}

auto CameraController::ProjectionMatrix(float aspect) const -> glm::mat4 {
  return MatPerspective(camera_.fov_y, aspect, camera_.znear, camera_.zfar);
}

}  // namespace vkr
