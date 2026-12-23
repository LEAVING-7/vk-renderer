#pragma once

#include <cstdint>

namespace vkr {

enum class CameraMode : std::uint8_t { kOrbit, kFps };

// Camera state shared between the renderer (mouse/keyboard input and
// view/projection computation) and the debug UI (sliders). Kept as plain
// data so neither side needs to know the other's class. Orbit mode uses
// target + spherical angles; FPS mode uses a free-fly position with
// yaw/pitch. Switching modes converts between the two representations so
// the current view direction/position is preserved.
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

struct LightingState {
  float azimuth_deg = 40.0F;
  float elevation_deg = 55.0F;
  float intensity = 5.0F;
  float exposure = 1.2F;
  float env_intensity = 0.8F;  // multiplier for the procedural environment IBL
};

// Playback state for glTF node animations (owned by the renderer, edited by
// the Animation window). The renderer samples the selected animation every
// frame and writes poses into the scene nodes' local TRS.
struct AnimationState {
  bool playing = false;
  bool loop = true;
  float time = 0.0F;
  float speed = 1.0F;
  std::int32_t current = -1;  // index into GltfScene::animations, -1 = none
};

struct RenderSettings {
  bool wireframe = false;
  bool shadow_enabled = true;
  bool vsync = true;
  bool capture_screenshot = false;                     // one-shot: renderer captures then clears
  float clear_color[4] = {0.36F, 0.34F, 0.29F, 1.0F};  // warm studio backdrop tone
  // Debug shading override: 0 lit (PBR), 1 base color, 2 world normals,
  // 3 metallic, 4 roughness, 5 UV checker. Mirrored into FrameData (set 0).
  int debug_mode = 0;
  // Turntable: slowly orbits the camera azimuth in Orbit mode.
  bool auto_rotate = false;
  float rotate_speed = 30.0F;  // degrees per second
  // Scene draw mode: true = indirect multi-draw with instance data in an
  // SSBO (gl_DrawID-indexed), false = direct instanced draws with instance
  // data as vertex-input attributes. Runtime-switchable for comparison.
  bool indirect_draw = true;
};

// Read-only per-frame statistics snapshot handed to the UI.
struct FrameStats {
  double frame_ms = 0.0;       // smoothed (EMA) for the numeric readout
  float last_frame_ms = 0.0F;  // raw last frame, for the history graph
  std::uint64_t frames_presented = 0;
  std::uint32_t draw_calls = 0;
  std::uint32_t triangles = 0;
};

// Per-pass GPU durations (milliseconds) read back from timestamp queries
// written during a previous frame's recording; `valid` is false until the
// first completed frame's results are available.
struct PassTimings {
  bool valid = false;
  float shadow_ms = 0.0F;
  float gbuffer_ms = 0.0F;
  float lighting_ms = 0.0F;
  float transparency_ms = 0.0F;
  float tonemap_ms = 0.0F;
  float ui_ms = 0.0F;
  float total_ms = 0.0F;  // shadow start -> UI end, GPU timeline
};

}  // namespace vkr
