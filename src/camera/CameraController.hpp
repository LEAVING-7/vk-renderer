#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/AppState.hpp"
#include "scene/GltfLoader.hpp"

#include <glm/glm.hpp>

namespace vkr {

// Movement keys held for the FPS camera (mapped from physical scancodes by
// the renderer's event handling, layout independent).
enum class MoveKey : std::size_t { kForward, kBack, kLeft, kRight, kDown, kUp, kFast, kCount };

inline constexpr std::size_t kMoveKeyCount = static_cast<std::size_t>(MoveKey::kCount);

// Owns the camera state shared with the debug UI plus the camera logic:
// orbit <-> FPS conversion, scene framing, mouse-driven orbit/pan/look/zoom
// and FPS movement. The renderer only feeds input events and reads the
// resulting matrices.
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

  // Frames the orbit camera from the scene's first glTF camera (or its fit
  // bounds when there is none) and remembers that view for ResetView.
  void InitFromScene(const GltfScene &scene);
  // Returns to the view saved by InitFromScene (switches to Orbit).
  void ResetView();
  // Points the orbit camera at the scene fit-bounds center at a fitting
  // distance (switches to Orbit).
  void FrameModel(const GltfScene &scene, float aspect);
  // Switches the camera mode, converting position/angles so the current view
  // is preserved.
  void SetMode(CameraMode mode);

  // Orbit-camera mouse input (drag deltas in pixels).
  void Orbit(float delta_x, float delta_y);
  void Pan(float delta_x, float delta_y);
  // FPS-camera mouse look (drag deltas in pixels).
  void Look(float delta_x, float delta_y);
  // Mouse wheel: orbit distance in Orbit mode, movement speed in FPS mode.
  void Zoom(float wheel_delta);
  // Turntable rotation (radians added to the orbit azimuth).
  void RotateAzimuth(float radians);

  void SetMoveKey(MoveKey key, bool down);
  void ClearMoveKeys();
  // Translates the held movement keys into FPS camera motion.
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

}  // namespace vkr
