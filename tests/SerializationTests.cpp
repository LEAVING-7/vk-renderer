#include <doctest/doctest.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

#include "asset/AssetRegistry.hpp"
#include "world/SceneSchema.hpp"
#include "world/Serialization.hpp"
#include "world/World.hpp"

namespace vkr::test {
namespace {

auto CubePath() -> std::string {
  return std::string(VKR_TEST_SOURCE_DIR) + "/assets/animated_cube/cube.gltf";
}

auto ReadFile(const std::filesystem::path &path) -> std::string {
  std::FILE *file = std::fopen(path.string().c_str(), "rb");
  if (file == nullptr) {
    return {};
  }
  std::fseek(file, 0, SEEK_END);
  const long size = std::ftell(file);
  std::rewind(file);
  std::string out(size > 0 ? static_cast<std::size_t>(size) : 0, '\0');
  if (!out.empty()) {
    static_cast<void>(std::fread(out.data(), 1, out.size(), file));
  }
  std::fclose(file);
  return out;
}

auto WriteFile(const std::filesystem::path &path, std::string_view text) -> bool {
  std::FILE *file = std::fopen(path.string().c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  const std::size_t written =
      text.empty() ? 0 : std::fwrite(text.data(), 1, text.size(), file);
  const bool closed = std::fclose(file) == 0;
  return written == text.size() && closed;
}

}  // namespace

TEST_CASE("SceneRoundTripProducesIdenticalFile") {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / "scene_roundtrip";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::filesystem::path first_path = dir / "first.vkrscene";
  const std::filesystem::path second_path = dir / "second.vkrscene";

  AssetRegistry assets;
  const AssetId cube = assets.LoadModel(CubePath());
  REQUIRE(assets.State(cube) == AssetState::kReady);

  World world;
  LocalTransform root_transform;
  root_transform.translation = {1.0F, 2.0F, 3.0F};
  root_transform.scale = {2.0F, 1.0F, 1.0F};
  REQUIRE((world.InstantiatePrefab(assets, cube, root_transform) != entt::null));
  const entt::entity light = world.CreateEntity("TestSun");
  DirectionalLight directional;
  directional.azimuth_deg = 30.0F;
  directional.elevation_deg = 25.0F;
  directional.intensity = 7.5F;
  directional.active = false;
  world.Registry().emplace<DirectionalLight>(light, directional);
  const entt::entity point_entity = world.CreateEntity("TestPoint");
  PointLight point;
  point.color[0] = 1.0F;
  point.color[1] = 0.5F;
  point.color[2] = 0.25F;
  point.intensity = 42.0F;
  point.range = 9.5F;
  point.active = true;
  world.Registry().emplace<PointLight>(point_entity, point);
  world.Registry().get<LocalTransform>(point_entity).translation = {2.0F, 3.5F, -1.0F};
  const entt::entity spot_entity = world.CreateEntity("TestSpot");
  SpotLight spot;
  spot.color[0] = 0.3F;
  spot.color[1] = 0.7F;
  spot.color[2] = 1.0F;
  spot.intensity = 84.0F;
  spot.range = 14.5F;
  spot.inner_angle_deg = 12.0F;
  spot.outer_angle_deg = 28.0F;
  spot.active = false;
  world.Registry().emplace<SpotLight>(spot_entity, spot);
  world.Registry().get<LocalTransform>(spot_entity).translation = {-1.5F, 4.0F, 2.5F};

  REQUIRE(SaveWorldScene(world, assets, first_path.string()));

  AssetRegistry loaded_assets;
  World loaded_world;
  REQUIRE(LoadWorldScene(loaded_world, loaded_assets, first_path.string()));
  CHECK(!loaded_world.Registry().view<PrefabRoot>().empty());
  CHECK(!loaded_world.Registry().view<DirectionalLight>().empty());
  CHECK(loaded_world.Registry().view<PointLight>().size() == 1U);
  CHECK(loaded_world.Registry().view<SpotLight>().size() == 1U);
  {
    const entt::entity loaded_point = *loaded_world.Registry().view<PointLight>().begin();
    const PointLight &restored = loaded_world.Registry().get<PointLight>(loaded_point);
    CHECK((restored.intensity) == doctest::Approx(42.0F).epsilon(1e-4F));
    CHECK((restored.range) == doctest::Approx(9.5F).epsilon(1e-4F));
    CHECK((restored.color[1]) == doctest::Approx(0.5F).epsilon(1e-4F));
    CHECK(restored.active);
    const LocalTransform &local = loaded_world.Registry().get<LocalTransform>(loaded_point);
    CHECK((local.translation.x) == doctest::Approx(2.0F).epsilon(1e-4F));
    CHECK((local.translation.y) == doctest::Approx(3.5F).epsilon(1e-4F));
    CHECK((local.translation.z) == doctest::Approx(-1.0F).epsilon(1e-4F));
  }
  {
    const entt::entity loaded_spot = *loaded_world.Registry().view<SpotLight>().begin();
    const SpotLight &restored = loaded_world.Registry().get<SpotLight>(loaded_spot);
    CHECK((restored.intensity) == doctest::Approx(84.0F).epsilon(1e-4F));
    CHECK((restored.range) == doctest::Approx(14.5F).epsilon(1e-4F));
    CHECK((restored.inner_angle_deg) == doctest::Approx(12.0F).epsilon(1e-4F));
    CHECK((restored.outer_angle_deg) == doctest::Approx(28.0F).epsilon(1e-4F));
    CHECK(!restored.active);
  }
  REQUIRE(SaveWorldScene(loaded_world, loaded_assets, second_path.string()));

  const std::string first = ReadFile(first_path);
  const std::string second = ReadFile(second_path);
  CHECK(!first.empty());
  CHECK(first == second);
  CHECK(first.front() == '{');
  CHECK(first.find("\"version\": 3") != std::string::npos);
  CHECK(first.find("\"point_lights\"") != std::string::npos);
  CHECK(first.find("\"spot_lights\"") != std::string::npos);
}

TEST_CASE("SceneJsonLoaderEnforcesSchemaContract") {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / "scene_strict";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);

  const std::filesystem::path valid_path = dir / "valid.vkrscene";
  REQUIRE(WriteFile(valid_path, R"({
    "version": 3,
    "prefabs": [],
    "directional_lights": [
      {"name": "Key", "azimuth_deg": 10, "elevation_deg": 20,
       "intensity": 3, "active": false}
    ],
    "point_lights": [],
    "spot_lights": []
  })"));
  {
    AssetRegistry assets;
    World world;
    CHECK(LoadWorldScene(world, assets, valid_path.string()));
    REQUIRE(world.Registry().view<DirectionalLight>().size() == 1U);
    const DirectionalLight &directional = world.Registry().get<DirectionalLight>(
        *world.Registry().view<DirectionalLight>().begin());
    CHECK((directional.azimuth_deg) == doctest::Approx(10.0F).epsilon(1e-4F));
    CHECK((directional.intensity) == doctest::Approx(3.0F).epsilon(1e-4F));
    CHECK(!directional.active);
  }

  const std::filesystem::path unknown_path = dir / "unknown.vkrscene";
  REQUIRE(WriteFile(unknown_path, R"({
    "version": 3,
    "prefabs": [],
    "directional_lights": [
      {"name": "Key", "azimuth_deg": 10, "elevation_deg": 20,
       "intensity": 3, "active": true, "future_field": true}
    ],
    "point_lights": [],
    "spot_lights": []
  })"));
  {
    AssetRegistry assets;
    World world;
    CHECK(!LoadWorldScene(world, assets, unknown_path.string()));
  }

  const std::filesystem::path missing_path = dir / "missing.vkrscene";
  REQUIRE(WriteFile(missing_path, R"({
    "version": 3,
    "prefabs": [],
    "directional_lights": [],
    "point_lights": []
  })"));
  {
    AssetRegistry assets;
    World world;
    CHECK(!LoadWorldScene(world, assets, missing_path.string()));
  }

  const std::filesystem::path version_path = dir / "version.vkrscene";
  REQUIRE(WriteFile(version_path, R"({
    "version": 2,
    "prefabs": [],
    "directional_lights": [],
    "point_lights": [],
    "spot_lights": []
  })"));
  {
    AssetRegistry assets;
    World world;
    CHECK(!LoadWorldScene(world, assets, version_path.string()));
  }
}

TEST_CASE("SceneSchemaMatchesCheckedInFile") {
  std::string schema;
  REQUIRE(WriteSceneSchema(schema));
  const std::filesystem::path path =
      std::filesystem::path(VKR_TEST_SOURCE_DIR) / "schemas" / "vkrscene.schema.json";
  const std::string checked_in = ReadFile(path);
  CHECK(!schema.empty());
  CHECK(schema == checked_in);
  CHECK(schema.find("\"$schema\"") != std::string::npos);
  CHECK(schema.find("\"point_lights\"") != std::string::npos);
  CHECK(schema.find("\"additionalProperties\": false") != std::string::npos);
}

}  // namespace vkr::test
