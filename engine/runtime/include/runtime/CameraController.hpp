#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "asset/AssetRegistry.hpp"
#include "render/RenderTypes.hpp"
#include "world/World.hpp"

#include <entt/entt.hpp>

#include <glm/glm.hpp>

namespace vkr {

enum class CameraMode : std::uint8_t { kOrbit, kFps };

// Editable camera rig state shared by the debug UI and the controller. Orbit
// mode uses target + spherical angles; FPS mode uses a free-fly position with
// yaw/pitch. The controller writes the resulting pose into a world camera
// entity's LocalTransform + CameraComponent components every frame.
struct CameraState {
  CameraMode mode = CameraMode::kOrbit;
  // Orbit mode.
  float target[3] = {0.0F, 0.0F, 0.0F};
  float azimuth = 0.8F;
  float polar = 1.1F;
  float distance = 10.0F;
  // FPS mode: yaw around Y (0 looks along -Z, positive turns right),
  // pitch around X (positive looks up), both in radians.
  float position[3] = {0.0F, 0.0F, 0.0F};
  float yaw = 0.0F;
  float pitch = 0.0F;
  float move_speed = 5.0F;  // world units per second (Shift = 4x)
  // Shared projection parameters.
  float fov_y = 0.628F;
  float znear = 0.05F;
  float zfar = 500.0F;
};

// Movement keys held for the FPS camera (layout independent).
enum class MoveKey : std::size_t { kForward, kBack, kLeft, kRight, kDown, kUp, kFast, kCount };

inline constexpr std::size_t kMoveKeyCount = static_cast<std::size_t>(MoveKey::kCount);

class CameraController final {
 public:
  [[nodiscard]]
  auto State() -> CameraState & {
    return camera_;
  }

  [[nodiscard]]
  auto State() const -> const CameraState & {
    return camera_;
  }

  [[nodiscard]]
  auto Mode() const -> CameraMode {
    return camera_.mode;
  }

  // Frames the orbit camera from a world camera entity (glTF camera or default)
  // or from the world's visible bounds, and remembers that view for ResetView.
  void InitFromWorld(const World &world, const AssetRegistry &assets,
                     entt::entity camera_entity);

  // Writes the current orbit/FPS pose into the camera entity's LocalTransform
  // and Camera component (subsequent TransformSystem propagation updates the
  // WorldTransform used by BuildRenderView).
  void SyncToWorld(World &world, entt::entity camera_entity) const;

  void ResetView();
  void FrameModel(const World &world, const AssetRegistry &assets, float aspect);
  void SetMode(CameraMode mode);

  void Orbit(float delta_x, float delta_y);
  void Pan(float delta_x, float delta_y);
  void Look(float delta_x, float delta_y);
  void Zoom(float wheel_delta);
  void RotateAzimuth(float radians);

  void SetMoveKey(MoveKey key, bool down);
  void ClearMoveKeys();
  void UpdateFpsMovement(double delta_seconds);

  [[nodiscard]]
  auto EyePosition() const -> glm::vec3;
  [[nodiscard]]
  auto ViewMatrix() const -> glm::mat4;
  [[nodiscard]]
  auto ProjectionMatrix(float aspect) const -> glm::mat4;

 private:
  struct SavedView {
    float target[3] = {};
    float azimuth = 0.0F;
    float polar = 0.0F;
    float distance = 0.0F;
  };

  CameraState camera_;
  SavedView initial_view_{};
  std::array<bool, kMoveKeyCount> move_keys_{};
};

// Builds a renderer view snapshot from a world camera entity.
auto BuildRenderView(const World &world, entt::entity camera_entity, float aspect) -> RenderView;

}  // namespace vkr
