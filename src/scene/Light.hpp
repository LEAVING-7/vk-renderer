#pragma once

namespace vkr {

// Editable directional light + exposure + IBL settings shared by the UI and
// the application frame builder. (Scene owns the instantiated light data;
// this struct is the application-side control state.)
struct LightingState {
  float azimuth_deg = 40.0F;
  float elevation_deg = 55.0F;
  float intensity = 5.0F;
  float exposure = 1.2F;
  float env_intensity = 0.8F;
};

}  // namespace vkr
