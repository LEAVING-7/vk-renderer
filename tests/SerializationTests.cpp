#include "TestHarness.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "asset/AssetRegistry.hpp"
#include "world/Serialization.hpp"
#include "world/World.hpp"

namespace vkr::test {
namespace {

auto CubePath() -> std::string {
  return std::string(VKR_TEST_SOURCE_DIR) + "/examples/animated_cube/cube.gltf";
}

auto ReadFile(const std::filesystem::path &path) -> std::string {
  std::ifstream file(path, std::ios::binary);
  std::ostringstream stream;
  stream << file.rdbuf();
  return stream.str();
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

  VKR_REQUIRE(SaveWorldScene(world, assets, first_path.string()));

  AssetRegistry loaded_assets;
  World loaded_world;
  VKR_REQUIRE(LoadWorldScene(loaded_world, loaded_assets, first_path.string()));
  VKR_CHECK(!loaded_world.Registry().view<PrefabRoot>().empty());
  VKR_CHECK(!loaded_world.Registry().view<DirectionalLight>().empty());
  VKR_REQUIRE(SaveWorldScene(loaded_world, loaded_assets, second_path.string()));

  const std::string first = ReadFile(first_path);
  const std::string second = ReadFile(second_path);
  VKR_CHECK(!first.empty());
  VKR_CHECK(first == second);
}

VKR_TEST(SceneLoaderIgnoresUnknownRecords) {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / "scene_unknown";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::filesystem::path path = dir / "unknown.vkrscene";

  {
    std::ofstream file(path);
    file << "vkrscene 1\n";
    file << "future_record {\"hello\": 1}\n";
    file << "directional_light \"Key\" 10 20 3 1\n";
  }

  AssetRegistry assets;
  World world;
  VKR_CHECK(LoadWorldScene(world, assets, path.string()));
  VKR_CHECK(!world.Registry().view<DirectionalLight>().empty());
}

}  // namespace vkr::test
