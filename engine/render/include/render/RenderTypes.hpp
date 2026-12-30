#pragma once

#include <cstdint>

#include "core/MathUtil.hpp"
#include "core/Stats.hpp"

#include <glm/glm.hpp>

namespace vkr {

// Quality switches: user/platform settings that change which optional
// pipeline features run.
struct QualitySettings {
  bool shadow_enabled = true;
  bool occlusion_culling = false;  // temporal two-phase Hi-Z occlusion cull
  bool clustered_lights = true;    // off = brute-force local-light reference
  bool taa_enabled = true;         // Halton jitter + history reprojection
  float taa_blend = 0.1F;          // current-frame weight in the history blend (0.01..1)
};

// Scene/environment look: safe to swap per level or region; continuous fields
// (exposure, fog, bloom) are interpolatable, discrete fields (env map, LUTs)
// switch. Kept as plain data in the render layer.
struct EnvironmentProfile {
  float clear_color[4] = {0.36F, 0.34F, 0.29F, 1.0F};  // warm studio backdrop tone
  float exposure = 1.2F;
  float env_intensity = 0.8F;
  // Environment background (sky) pass.
  bool sky_enabled = true;
  float sky_intensity = 0.6F;
  // HDR bloom applied before ACES tonemapping.
  bool bloom_enabled = true;
  float bloom_threshold = 1.0F;
  float bloom_intensity = 0.1F;
};

// Development/debug overrides, never persisted with a scene.
struct DebugSettings {
  bool wireframe = false;
  // Debug shading override: 0 lit (PBR), 1 base color, 2 world normals,
  // 3 metallic, 4 roughness, 5 UV checker, 6 shadow cascades.
  int debug_mode = 0;
  bool capture_screenshot = false;  // one-shot: renderer captures then clears
};

// Complete view profile submitted per frame: grouped quality/environment/debug
// data plus viewer presentation flags.
struct RenderProfile {
  QualitySettings quality{};
  EnvironmentProfile environment{};
  DebugSettings debug{};
  bool vsync = true;
  // Turntable (viewer camera): slowly orbits the camera azimuth in Orbit mode.
  bool auto_rotate = false;
  float rotate_speed = 30.0F;  // degrees per second
};

// Legacy name used by existing call sites; equivalent to RenderProfile.
using RenderSettings = RenderProfile;

// Opaque render-target handle. Target 0 is the window swapchain; additional
// targets (e.g. an editor viewport) can be registered later without changing
// RenderView.
struct RenderTargetHandle {
  std::uint32_t index = 0;
  friend auto operator==(const RenderTargetHandle &, const RenderTargetHandle &) -> bool = default;
};

// One camera view submitted to the renderer. The renderer never reads a camera
// entity directly; the runtime/render-sync builds this snapshot.
struct RenderView {
  glm::mat4 view{1.0F};
  glm::mat4 projection{1.0F};
  glm::vec3 eye{0.0F};
  float near_plane = 0.05F;
  float far_plane = 500.0F;
  RenderTargetHandle target{};
};

}  // namespace vkr
