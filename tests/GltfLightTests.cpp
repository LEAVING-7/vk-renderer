#include <doctest/doctest.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

#include "asset/AssetRegistry.hpp"
#include "world/Serialization.hpp"
#include "world/World.hpp"

namespace vkr::test {
namespace {

constexpr float kPi = 3.14159265358979323846F;

auto WriteText(const std::filesystem::path &path, std::string_view text) -> bool {
  std::FILE *file = std::fopen(path.string().c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  const std::size_t written =
      text.empty() ? 0 : std::fwrite(text.data(), 1, text.size(), file);
  return std::fclose(file) == 0 && written == text.size();
}

auto MakeLightGltf() -> std::string {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / "gltf_lights";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::filesystem::path path = dir / "lights.gltf";
  constexpr std::string_view kJson = R"({
    "asset": {"version": "2.0"},
    "extensionsUsed": ["KHR_lights_punctual"],
    "extensions": {
      "KHR_lights_punctual": {
        "lights": [
          {"type": "directional", "name": "Sun", "color": [1.0, 0.9, 0.8], "intensity": 3.5},
          {"type": "point", "name": "BarePoint", "color": [1.0, 0.5, 0.25], "intensity": 40.0},
          {"type": "point", "name": "WarmPoint", "color": [0.2, 0.6, 1.0],
           "intensity": 60.0, "range": 12.5},
          {"type": "spot", "name": "KeySpot", "color": [1.0, 1.0, 1.0],
           "intensity": 90.0, "range": 15.0,
           "spot": {"innerConeAngle": 0.2, "outerConeAngle": 0.5}}
        ]
      }
    },
    "nodes": [
      {"name": "Sun", "rotation": [0.0, 0.70710678, 0.0, 0.70710678],
       "extensions": {"KHR_lights_punctual": {"light": 0}}},
      {"name": "BarePoint", "translation": [1.0, 2.0, 3.0],
       "extensions": {"KHR_lights_punctual": {"light": 1}}},
      {"name": "WarmPoint", "translation": [4.0, 5.0, 6.0],
       "extensions": {"KHR_lights_punctual": {"light": 2}}},
      {"name": "KeySpot", "translation": [0.0, 5.0, 0.0],
       "rotation": [0.70710678, 0.0, 0.0, 0.70710678],
       "extensions": {"KHR_lights_punctual": {"light": 3}}}
    ],
    "scenes": [{"nodes": [0, 1, 2, 3]}],
    "scene": 0
  })";
  REQUIRE(WriteText(path, kJson));
  return path.string();
}

auto FindEntityByName(const World &world, std::string_view name) -> entt::entity {
  for (const entt::entity entity : world.Registry().view<Name>()) {
    if (world.Registry().get<Name>(entity).value == name) {
      return entity;
    }
  }
  return entt::null;
}

}  // namespace

TEST_CASE("GltfLightsPunctualImport") {
  const std::string path = MakeLightGltf();
  AssetRegistry assets;
  const AssetId model = assets.LoadModel(path);
  REQUIRE(assets.State(model) == AssetState::kReady);
  const ModelData *data = assets.Model(model);
  REQUIRE(data != nullptr);
  REQUIRE(data->lights.size() == 4U);
  CHECK(data->lights[0].type == LightTemplateType::kDirectional);
  CHECK(data->lights[1].type == LightTemplateType::kPoint);
  CHECK(data->lights[3].type == LightTemplateType::kSpot);

  World world;
  REQUIRE((world.InstantiatePrefab(assets, model) != entt::null));
  CHECK(world.Registry().view<DirectionalLight>().size() == 1U);
  CHECK(world.Registry().view<PointLight>().size() == 2U);
  CHECK(world.Registry().view<SpotLight>().size() == 1U);

  {
    const entt::entity sun = FindEntityByName(world, "Sun");
    REQUIRE(world.Registry().valid(sun));
    const DirectionalLight &light = world.Registry().get<DirectionalLight>(sun);
    // Local -Z rotated +90 degrees around Y emits along -X, so the vector
    // towards the light points along +X: azimuth 90, elevation 0.
    CHECK(light.azimuth_deg == doctest::Approx(90.0F).epsilon(1e-4F));
    CHECK(light.elevation_deg == doctest::Approx(0.0F).epsilon(1e-4F));
    CHECK(light.intensity == doctest::Approx(3.5F));
    CHECK(light.active);
  }
  {
    const entt::entity entity = FindEntityByName(world, "BarePoint");
    REQUIRE(world.Registry().valid(entity));
    const PointLight &light = world.Registry().get<PointLight>(entity);
    CHECK(light.intensity == doctest::Approx(40.0F));
    CHECK(light.range == doctest::Approx(kDefaultLocalLightRangeMeters));
    CHECK(light.color[1] == doctest::Approx(0.5F).epsilon(1e-5F));
    const glm::vec4 origin = world.WorldMatrix(entity) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F);
    CHECK(origin.x == doctest::Approx(1.0F));
    CHECK(origin.y == doctest::Approx(2.0F));
    CHECK(origin.z == doctest::Approx(3.0F));
  }
  {
    const entt::entity entity = FindEntityByName(world, "WarmPoint");
    REQUIRE(world.Registry().valid(entity));
    const PointLight &light = world.Registry().get<PointLight>(entity);
    CHECK(light.intensity == doctest::Approx(60.0F));
    CHECK(light.range == doctest::Approx(12.5F));
    CHECK(light.color[2] == doctest::Approx(1.0F).epsilon(1e-5F));
  }
  {
    const entt::entity entity = FindEntityByName(world, "KeySpot");
    REQUIRE(world.Registry().valid(entity));
    const SpotLight &light = world.Registry().get<SpotLight>(entity);
    CHECK(light.inner_angle_deg == doctest::Approx(0.2F * 180.0F / kPi).epsilon(1e-4F));
    CHECK(light.outer_angle_deg == doctest::Approx(0.5F * 180.0F / kPi).epsilon(1e-4F));
    CHECK(light.range == doctest::Approx(15.0F));
    CHECK(light.intensity == doctest::Approx(90.0F));
    const glm::vec3 forward = -glm::vec3(world.WorldMatrix(entity)[2]);
    CHECK(forward.x == doctest::Approx(0.0F).epsilon(1e-5F));
    CHECK(forward.y == doctest::Approx(1.0F).epsilon(1e-5F));
    CHECK(forward.z == doctest::Approx(0.0F).epsilon(1e-5F));
  }
}

TEST_CASE("PrefabLightsAreNotDuplicatedBySceneSerialization") {
  const std::string path = MakeLightGltf();
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / "gltf_lights_scene";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);

  AssetRegistry assets;
  const AssetId model = assets.LoadModel(path);
  REQUIRE(assets.State(model) == AssetState::kReady);
  World world;
  REQUIRE((world.InstantiatePrefab(assets, model) != entt::null));

  // A light created outside the prefab must still be serialized.
  const entt::entity standalone = world.CreateEntity("StandalonePoint");
  PointLight point;
  point.intensity = 7.0F;
  point.range = 4.0F;
  world.Registry().emplace<PointLight>(standalone, point);
  world.Registry().get<LocalTransform>(standalone).translation = {7.0F, 0.0F, 0.0F};

  const std::filesystem::path first = dir / "first.vkrscene";
  const std::filesystem::path second = dir / "second.vkrscene";
  REQUIRE(SaveWorldScene(world, assets, first.string()));

  AssetRegistry loaded_assets;
  World loaded;
  REQUIRE(LoadWorldScene(loaded, loaded_assets, first.string()));
  CHECK(loaded.Registry().view<DirectionalLight>().size() == 1U);
  CHECK(loaded.Registry().view<PointLight>().size() == 3U);
  CHECK(loaded.Registry().view<SpotLight>().size() == 1U);
  CHECK(loaded.Registry().valid(FindEntityByName(loaded, "StandalonePoint")));

  REQUIRE(SaveWorldScene(loaded, loaded_assets, second.string()));
  AssetRegistry reloaded_assets;
  World reloaded;
  REQUIRE(LoadWorldScene(reloaded, reloaded_assets, second.string()));
  CHECK(reloaded.Registry().view<DirectionalLight>().size() == 1U);
  CHECK(reloaded.Registry().view<PointLight>().size() == 3U);
  CHECK(reloaded.Registry().view<SpotLight>().size() == 1U);
}

}  // namespace vkr::test
