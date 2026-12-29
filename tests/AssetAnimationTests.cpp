#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "animation/AnimationSystem.hpp"
#include "asset/AssetRegistry.hpp"
#include "world/TransformSystem.hpp"
#include "world/World.hpp"

namespace vkr::test {
namespace {

auto CubePath() -> std::string {
  return std::string(VKR_TEST_SOURCE_DIR) + "/assets/animated_cube/cube.gltf";
}

auto MakeTempDir(const char *name) -> std::filesystem::path {
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path() / "vkr_tests" / name;
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

}  // namespace

TEST_CASE("AssetIdNormalizesPathCaseOnWindowsOnly") {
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
  CHECK(original == variant);
#else
  CHECK(!(original == variant));
#endif
  CHECK(original.Valid());
  CHECK(variant.Valid());
}

TEST_CASE("AssetRegistryReleasesCpuPayloadsAfterHandoff") {
  AssetRegistry assets;
  const AssetId cube = assets.LoadModel(CubePath());
  REQUIRE(assets.State(cube) == AssetState::kReady);
  const ModelData *model = assets.Model(cube);
  REQUIRE(model != nullptr);
  std::size_t mesh_index = 0;
  while (mesh_index < model->meshes.size() && model->meshes[mesh_index].vertices.empty()) {
    ++mesh_index;
  }
  REQUIRE(mesh_index < model->meshes.size());
  const std::size_t vertex_count = model->meshes[mesh_index].vertices.size();
  const std::size_t index_count = model->meshes[mesh_index].indices.size();
  REQUIRE(vertex_count > 0);
  REQUIRE(index_count > 0);

  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;
  CHECK(assets.TakeMeshGeometry(cube, static_cast<std::uint32_t>(mesh_index), vertices, indices));
  CHECK(vertices.size() == vertex_count);
  CHECK(indices.size() == index_count);
  CHECK(model->meshes[mesh_index].vertices.empty());
  CHECK(model->meshes[mesh_index].indices.empty());
  CHECK(!assets.TakeMeshGeometry(cube, 9999U, vertices, indices));

  assets.ReleaseDecodedTextures(cube);
  CHECK(model->decoded_textures.empty());
  for (const Image &image : model->images) {
    CHECK(image.encoded.empty());
    CHECK(image.mapping == nullptr);
    CHECK(image.owned_bytes == nullptr);
  }
}

TEST_CASE("PausedAnimationLeavesManualEditsAlone") {
  AssetRegistry assets;
  const AssetId cube = assets.LoadModel(CubePath());
  REQUIRE(assets.State(cube) == AssetState::kReady);
  const ModelData *model = assets.Model(cube);
  REQUIRE(model != nullptr);
  REQUIRE(!model->animations.empty());

  World world;
  const entt::entity root = world.InstantiatePrefab(assets, cube);
  REQUIRE((root != entt::null));
  const PrefabRoot &prefab = world.Registry().get<PrefabRoot>(root);
  const Animation &animation = model->animations.front();
  REQUIRE(!animation.channels.empty());

  AnimationSystem animator;
  animator.Load(world, assets, 0.0F);
  REQUIRE(animator.ActiveAsset() == cube);
  REQUIRE(animator.State().current == 0);
  CHECK(!animator.State().playing);

  // The first paused update samples the initial pose once.
  animator.Update(0.0, world, assets);

  const AnimationChannel &channel = animation.channels.front();
  REQUIRE(channel.node >= 0);
  const auto node_index = static_cast<std::size_t>(channel.node);
  REQUIRE(node_index < prefab.node_entities.size());
  const entt::entity node = prefab.node_entities[node_index];
  REQUIRE(world.Registry().valid(node));

  LocalTransform &local = world.Registry().get<LocalTransform>(node);
  const glm::vec3 manual_translation(123.0F, 456.0F, 789.0F);
  local.translation = manual_translation;
  local.scale = glm::vec3(2.0F, 3.0F, 4.0F);
  world.MarkTransformDirty(node);

  // Paused with unchanged time/clip: sampling must not overwrite edits or
  // re-dirty the subtree.
  animator.Update(1.0 / 60.0, world, assets);
  TransformSystem{}.Propagate(world);
  CHECK((local.translation.x) == doctest::Approx(manual_translation.x).epsilon(1e-5F));
  CHECK((local.scale.x) == doctest::Approx(2.0F).epsilon(1e-5F));
  CHECK(world.Registry().view<DirtyTransform>().empty());

  // Scrubbing time changes the sampled value even while paused.
  animator.State().time = 0.5F;
  animator.Update(0.0, world, assets);
  TransformSystem{}.Propagate(world);
  const bool pose_changed =
      local.translation != manual_translation || local.scale != glm::vec3(2.0F, 3.0F, 4.0F);
  CHECK(pose_changed);
}

TEST_CASE("PlayingAnimationAdvancesAndSamples") {
  AssetRegistry assets;
  const AssetId cube = assets.LoadModel(CubePath());
  REQUIRE(assets.State(cube) == AssetState::kReady);

  World world;
  REQUIRE((world.InstantiatePrefab(assets, cube) != entt::null));

  AnimationSystem animator;
  animator.Load(world, assets, 0.0F);
  REQUIRE(animator.State().current >= 0);
  const float before_time = animator.State().time;
  animator.State().playing = true;
  animator.Update(0.25, world, assets);
  CHECK(animator.State().time > before_time);
  CHECK(animator.State().playing);
}

}  // namespace vkr::test
