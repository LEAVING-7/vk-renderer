#include "TestHarness.hpp"

#include <filesystem>
#include <string>

#include "animation/AnimationSystem.hpp"
#include "asset/AssetRegistry.hpp"
#include "world/TransformSystem.hpp"
#include "world/World.hpp"

namespace vkr::test {
namespace {

auto CubePath() -> std::string {
  return std::string(VKR_TEST_SOURCE_DIR) + "/examples/animated_cube/cube.gltf";
}

auto MakeTempDir(const char *name) -> std::filesystem::path {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / name;
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

}  // namespace

VKR_TEST(AssetIdNormalizesPathCaseOnWindowsOnly) {
  const std::filesystem::path dir = MakeTempDir("asset_case");
  const std::filesystem::path source_gltf = CubePath();
  const std::filesystem::path source_bin =
      std::filesystem::path(CubePath()).parent_path() / "cube.bin";
  std::filesystem::copy_file(source_gltf, dir / "cube.gltf",
                             std::filesystem::copy_options::overwrite_existing);
  std::filesystem::copy_file(source_bin, dir / "cube.bin",
                             std::filesystem::copy_options::overwrite_existing);

  std::filesystem::path original_path = dir / "cube.gltf";
  std::filesystem::path variant_path = dir / "CUBE.gltf";
#if !defined(_WIN32)
  // Case-sensitive file systems need a distinct file to compare path ids.
  std::filesystem::copy_file(source_gltf, variant_path,
                             std::filesystem::copy_options::overwrite_existing);
#endif

  AssetRegistry assets;
  const AssetId original = assets.LoadModel(original_path.string());
  const AssetId variant = assets.LoadModel(variant_path.string());
#if defined(_WIN32)
  VKR_CHECK(original == variant);
#else
  VKR_CHECK(!(original == variant));
#endif
  VKR_CHECK(original.Valid());
  VKR_CHECK(variant.Valid());
}

VKR_TEST(PausedAnimationLeavesManualEditsAlone) {
  AssetRegistry assets;
  const AssetId cube = assets.LoadModel(CubePath());
  VKR_REQUIRE(assets.State(cube) == AssetState::kReady);
  const ModelData *model = assets.Model(cube);
  VKR_REQUIRE(model != nullptr);
  VKR_REQUIRE(!model->animations.empty());

  World world;
  const entt::entity root = world.InstantiatePrefab(assets, cube);
  VKR_REQUIRE(root != entt::null);
  const PrefabRoot &prefab = world.Registry().get<PrefabRoot>(root);
  const Animation &animation = model->animations.front();
  VKR_REQUIRE(!animation.channels.empty());

  AnimationSystem animator;
  animator.Load(world, assets, 0.0F);
  VKR_REQUIRE(animator.ActiveAsset() == cube);
  VKR_REQUIRE(animator.State().current == 0);
  VKR_CHECK(!animator.State().playing);

  // The first paused update samples the initial pose once.
  animator.Update(0.0, world, assets);

  const AnimationChannel &channel = animation.channels.front();
  VKR_REQUIRE(channel.node >= 0);
  const auto node_index = static_cast<std::size_t>(channel.node);
  VKR_REQUIRE(node_index < prefab.node_entities.size());
  const entt::entity node = prefab.node_entities[node_index];
  VKR_REQUIRE(world.Registry().valid(node));

  LocalTransform &local = world.Registry().get<LocalTransform>(node);
  const glm::vec3 manual_translation(123.0F, 456.0F, 789.0F);
  local.translation = manual_translation;
  local.scale = glm::vec3(2.0F, 3.0F, 4.0F);
  world.MarkTransformDirty(node);

  // Paused with unchanged time/clip: sampling must not overwrite edits or
  // re-dirty the subtree.
  animator.Update(1.0 / 60.0, world, assets);
  TransformSystem{}.Propagate(world);
  VKR_CHECK_NEAR(local.translation.x, manual_translation.x, 1e-5F);
  VKR_CHECK_NEAR(local.scale.x, 2.0F, 1e-5F);
  VKR_CHECK(world.Registry().view<DirtyTransform>().empty());

  // Scrubbing time changes the sampled value even while paused.
  animator.State().time = 0.5F;
  animator.Update(0.0, world, assets);
  TransformSystem{}.Propagate(world);
  VKR_CHECK(local.translation != manual_translation || local.scale != glm::vec3(2.0F, 3.0F, 4.0F));
}

VKR_TEST(PlayingAnimationAdvancesAndSamples) {
  AssetRegistry assets;
  const AssetId cube = assets.LoadModel(CubePath());
  VKR_REQUIRE(assets.State(cube) == AssetState::kReady);

  World world;
  VKR_REQUIRE(world.InstantiatePrefab(assets, cube) != entt::null);

  AnimationSystem animator;
  animator.Load(world, assets, 0.0F);
  VKR_REQUIRE(animator.State().current >= 0);
  const float before_time = animator.State().time;
  animator.State().playing = true;
  animator.Update(0.25, world, assets);
  VKR_CHECK(animator.State().time > before_time);
  VKR_CHECK(animator.State().playing);
}

}  // namespace vkr::test
