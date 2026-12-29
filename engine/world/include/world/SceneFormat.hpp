#pragma once

#include <array>
#include <string>
#include <vector>

namespace vkr::scene {

inline constexpr int kFormatVersion = 3;

// Plain serialized scene document DTOs. Glaze reflects these aggregates
// directly, and SceneSchema.cpp derives the JSON Schema from the same types.

struct TransformData {
  std::array<float, 3> translation{0.0F, 0.0F, 0.0F};
  std::array<float, 4> rotation{0.0F, 0.0F, 0.0F, 1.0F};  // x, y, z, w
  std::array<float, 3> scale{1.0F, 1.0F, 1.0F};
};

struct PrefabData {
  std::string path;
  TransformData transform;
};

struct DirectionalLightData {
  std::string name = "Sun";
  float azimuth_deg = 40.0F;
  float elevation_deg = 55.0F;
  float intensity = 5.0F;
  bool active = true;
};

struct PointLightData {
  std::string name = "PointLight";
  TransformData transform;
  std::array<float, 3> color{1.0F, 1.0F, 1.0F};
  float intensity = 50.0F;
  float range = 10.0F;
  bool active = true;
};

struct SpotLightData {
  std::string name = "SpotLight";
  TransformData transform;
  std::array<float, 3> color{1.0F, 1.0F, 1.0F};
  float intensity = 80.0F;
  float range = 15.0F;
  float inner_angle_deg = 18.0F;
  float outer_angle_deg = 35.0F;
  bool active = true;
};

struct SceneData {
  int version = kFormatVersion;
  std::vector<PrefabData> prefabs;
  std::vector<DirectionalLightData> directional_lights;
  std::vector<PointLightData> point_lights;
  std::vector<SpotLightData> spot_lights;
};

}  // namespace vkr::scene
