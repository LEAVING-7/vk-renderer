#pragma once

#include <cstdint>

namespace vkr {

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
  float cull_ms = 0.0F;
  float shadow_ms = 0.0F;
  float hiz_ms = 0.0F;  // phase-1 GBuffer + Hi-Z pyramid + occlusion cull
  float gbuffer_ms = 0.0F;
  float ao_ms = 0.0F;
  float lighting_ms = 0.0F;
  float transparency_ms = 0.0F;
  float tonemap_ms = 0.0F;
  float ui_ms = 0.0F;
  float total_ms = 0.0F;  // cull start -> UI end, GPU timeline
};

}  // namespace vkr
