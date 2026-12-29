#include "TestHarness.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

#include "asset/AssetRegistry.hpp"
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

VKR_TEST(SceneRoundTripProducesIdenticalFile) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / "scene_roundtrip";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::filesystem::path first_path = dir / "first.vkrscene";
  const std::filesystem::path second_path = dir / "second.vkrscene";

  AssetRegistry assets;
  const AssetId cube = assets.LoadModel(CubePath());
  VKR_REQUIRE(assets.State(cube) == AssetState::kReady);

  World world;
  LocalTransform root_transform;
  root_transform.translation = {1.0F, 2.0F, 3.0F};
  root_transform.scale = {2.0F, 1.0F, 1.0F};
  VKR_REQUIRE(world.InstantiatePrefab(assets, cube, root_transform) != entt::null);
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

  VKR_REQUIRE(SaveWorldScene(world, assets, first_path.string()));

  AssetRegistry loaded_assets;
  World loaded_world;
  VKR_REQUIRE(LoadWorldScene(loaded_world, loaded_assets, first_path.string()));
  VKR_CHECK(!loaded_world.Registry().view<PrefabRoot>().empty());
  VKR_CHECK(!loaded_world.Registry().view<DirectionalLight>().empty());
  VKR_CHECK(loaded_world.Registry().view<PointLight>().size() == 1U);
  VKR_CHECK(loaded_world.Registry().view<SpotLight>().size() == 1U);
  {
    const entt::entity loaded_point = *loaded_world.Registry().view<PointLight>().begin();
    const PointLight &restored = loaded_world.Registry().get<PointLight>(loaded_point);
    VKR_CHECK_NEAR(restored.intensity, 42.0F, 1e-4F);
    VKR_CHECK_NEAR(restored.range, 9.5F, 1e-4F);
    VKR_CHECK_NEAR(restored.color[1], 0.5F, 1e-4F);
    VKR_CHECK(restored.active);
    const LocalTransform &local = loaded_world.Registry().get<LocalTransform>(loaded_point);
    VKR_CHECK_NEAR(local.translation.x, 2.0F, 1e-4F);
    VKR_CHECK_NEAR(local.translation.y, 3.5F, 1e-4F);
    VKR_CHECK_NEAR(local.translation.z, -1.0F, 1e-4F);
  }
  {
    const entt::entity loaded_spot = *loaded_world.Registry().view<SpotLight>().begin();
    const SpotLight &restored = loaded_world.Registry().get<SpotLight>(loaded_spot);
    VKR_CHECK_NEAR(restored.intensity, 84.0F, 1e-4F);
    VKR_CHECK_NEAR(restored.range, 14.5F, 1e-4F);
    VKR_CHECK_NEAR(restored.inner_angle_deg, 12.0F, 1e-4F);
    VKR_CHECK_NEAR(restored.outer_angle_deg, 28.0F, 1e-4F);
    VKR_CHECK(!restored.active);
  }
  VKR_REQUIRE(SaveWorldScene(loaded_world, loaded_assets, second_path.string()));

  const std::string first = ReadFile(first_path);
  const std::string second = ReadFile(second_path);
  VKR_CHECK(!first.empty());
  VKR_CHECK(first == second);
  VKR_CHECK(first.front() == '{');
  VKR_CHECK(first.find("\"version\": 3") != std::string::npos);
  VKR_CHECK(first.find("\"point_lights\"") != std::string::npos);
  VKR_CHECK(first.find("\"spot_lights\"") != std::string::npos);
}

VKR_TEST(SceneJsonLoaderIgnoresUnknownKeys) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / "scene_unknown";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::filesystem::path path = dir / "unknown.vkrscene";

  VKR_REQUIRE(WriteFile(path, R"({
    "version": 3,
    "future_record": {"hello": 1},
    "directional_lights": [
      {"name": "Key", "azimuth_deg": 10, "elevation_deg": 20,
       "intensity": 3, "future_field": true}
    ],
    "point_lights": [
      {"name": "Local", "future_nested": {"x": 1}}
    ]
  })"));

  AssetRegistry assets;
  World world;
  VKR_CHECK(LoadWorldScene(world, assets, path.string()));
  VKR_REQUIRE(world.Registry().view<DirectionalLight>().size() == 1U);
  VKR_REQUIRE(world.Registry().view<PointLight>().size() == 1U);
  const DirectionalLight &directional =
      world.Registry().get<DirectionalLight>(*world.Registry().view<DirectionalLight>().begin());
  VKR_CHECK_NEAR(directional.azimuth_deg, 10.0F, 1e-4F);
  VKR_CHECK_NEAR(directional.intensity, 3.0F, 1e-4F);
  VKR_CHECK(directional.active);
  const PointLight &point =
      world.Registry().get<PointLight>(*world.Registry().view<PointLight>().begin());
  VKR_CHECK_NEAR(point.intensity, 50.0F, 1e-4F);
  VKR_CHECK_NEAR(point.range, 10.0F, 1e-4F);
  VKR_CHECK(point.active);
}

VKR_TEST(SceneLoaderReadsLegacyV2Format) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / "scene_legacy";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::filesystem::path path = dir / "legacy.vkrscene";

  VKR_REQUIRE(WriteFile(path,
                        "vkrscene 2\n"
                        "future_record {\"hello\": 1}\n"
                        "directional_light \"Key\" 10 20 3 1\n"
                        "point_light \"P\" 1 2 3 0 0 0 1 1 1 1 1 1 1 42 9 1\n"
                        "spot_light \"S\" -1 2 3 0 0 0 1 1 1 1 0.5 0.75 1 60 12 15 30 0\n"));

  AssetRegistry assets;
  World world;
  VKR_CHECK(LoadWorldScene(world, assets, path.string()));
  VKR_CHECK(world.Registry().view<DirectionalLight>().size() == 1U);
  VKR_REQUIRE(world.Registry().view<PointLight>().size() == 1U);
  VKR_REQUIRE(world.Registry().view<SpotLight>().size() == 1U);
  const entt::entity point_entity = *world.Registry().view<PointLight>().begin();
  const PointLight &point = world.Registry().get<PointLight>(point_entity);
  VKR_CHECK_NEAR(point.intensity, 42.0F, 1e-4F);
  VKR_CHECK_NEAR(point.range, 9.0F, 1e-4F);
  VKR_CHECK(point.active);
  const LocalTransform &point_transform =
      world.Registry().get<LocalTransform>(point_entity);
  VKR_CHECK_NEAR(point_transform.translation.x, 1.0F, 1e-4F);
  VKR_CHECK_NEAR(point_transform.translation.z, 3.0F, 1e-4F);
  const entt::entity spot_entity = *world.Registry().view<SpotLight>().begin();
  const SpotLight &spot = world.Registry().get<SpotLight>(spot_entity);
  VKR_CHECK_NEAR(spot.outer_angle_deg, 30.0F, 1e-4F);
  VKR_CHECK(!spot.active);
}

}  // namespace vkr::test
