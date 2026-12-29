#include "world/Serialization.hpp"

#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

#include "core/Log.hpp"
#include "world/SceneFormat.hpp"

#include <glaze/json.hpp>

namespace vkr {
namespace scene_io {

struct SceneReadOpts : glz::opts {
  constexpr SceneReadOpts() {
    error_on_unknown_keys = true;
    error_on_missing_keys = true;
  }
  bool validate_trailing_whitespace = true;
};

struct SceneWriteOpts : glz::opts {
  constexpr SceneWriteOpts() {
    prettify = true;
    indentation_char = ' ';
    indentation_width = 2;
    new_lines_in_arrays = false;
  }
  char indentation_char = ' ';
  std::uint8_t indentation_width = 2;
  bool new_lines_in_arrays = false;
};

}  // namespace scene_io

namespace {

using namespace scene_io;

auto ToTransformDto(const LocalTransform &transform) -> scene::TransformData {
  return scene::TransformData{
      .translation = {transform.translation.x, transform.translation.y,
                      transform.translation.z},
      .rotation = {transform.rotation.x, transform.rotation.y, transform.rotation.z,
                   transform.rotation.w},
      .scale = {transform.scale.x, transform.scale.y, transform.scale.z},
  };
}

auto FromTransformDto(const scene::TransformData &dto) -> LocalTransform {
  LocalTransform transform;
  transform.translation = {dto.translation[0], dto.translation[1], dto.translation[2]};
  transform.rotation = glm::quat(dto.rotation[3], dto.rotation[0], dto.rotation[1],
                                 dto.rotation[2]);
  transform.scale = {dto.scale[0], dto.scale[1], dto.scale[2]};
  return transform;
}

auto EntityNameOr(const entt::registry &registry, entt::entity entity, const char *fallback)
    -> std::string {
  if (const Name *name = registry.try_get<Name>(entity); name != nullptr) {
    return name->value;
  }
  return fallback;
}

auto EntityLocalTransformOrIdentity(const entt::registry &registry, entt::entity entity)
    -> LocalTransform {
  if (const LocalTransform *local = registry.try_get<LocalTransform>(entity); local != nullptr) {
    return *local;
  }
  return LocalTransform{};
}

auto BuildSceneDto(const World &world, const AssetRegistry &assets) -> scene::SceneData {
  scene::SceneData doc;
  doc.version = scene::kFormatVersion;
  const entt::registry &registry = world.Registry();
  for (const entt::entity entity : registry.view<PrefabRoot>()) {
    const PrefabRoot &root = registry.get<PrefabRoot>(entity);
    const std::string *asset_path = assets.ModelPath(root.asset);
    if (asset_path == nullptr) {
      continue;
    }
    scene::PrefabData record;
    record.path = *asset_path;
    record.transform = ToTransformDto(EntityLocalTransformOrIdentity(registry, entity));
    doc.prefabs.push_back(std::move(record));
  }
  for (const entt::entity entity : registry.view<DirectionalLight>()) {
    const DirectionalLight &light = registry.get<DirectionalLight>(entity);
    scene::DirectionalLightData record;
    record.name = EntityNameOr(registry, entity, "Sun");
    record.azimuth_deg = light.azimuth_deg;
    record.elevation_deg = light.elevation_deg;
    record.intensity = light.intensity;
    record.active = light.active;
    doc.directional_lights.push_back(std::move(record));
  }
  for (const entt::entity entity : registry.view<PointLight>()) {
    const PointLight &light = registry.get<PointLight>(entity);
    scene::PointLightData record;
    record.name = EntityNameOr(registry, entity, "PointLight");
    record.transform = ToTransformDto(EntityLocalTransformOrIdentity(registry, entity));
    record.color = {light.color[0], light.color[1], light.color[2]};
    record.intensity = light.intensity;
    record.range = light.range;
    record.active = light.active;
    doc.point_lights.push_back(std::move(record));
  }
  for (const entt::entity entity : registry.view<SpotLight>()) {
    const SpotLight &light = registry.get<SpotLight>(entity);
    scene::SpotLightData record;
    record.name = EntityNameOr(registry, entity, "SpotLight");
    record.transform = ToTransformDto(EntityLocalTransformOrIdentity(registry, entity));
    record.color = {light.color[0], light.color[1], light.color[2]};
    record.intensity = light.intensity;
    record.range = light.range;
    record.inner_angle_deg = light.inner_angle_deg;
    record.outer_angle_deg = light.outer_angle_deg;
    record.active = light.active;
    doc.spot_lights.push_back(std::move(record));
  }
  return doc;
}

auto ApplySceneDto(World &world, AssetRegistry &assets, const std::string &path,
                   const scene::SceneData &doc) -> bool {
  for (const scene::PrefabData &record : doc.prefabs) {
    const AssetId asset = assets.LoadModel(record.path);
    if (assets.State(asset) != AssetState::kReady) {
      vkr::log::Error("scene '{}': failed to load prefab '{}'", path, record.path);
      return false;
    }
    if (world.InstantiatePrefab(assets, asset, FromTransformDto(record.transform)) == entt::null) {
      return false;
    }
  }
  for (const scene::DirectionalLightData &record : doc.directional_lights) {
    const entt::entity entity = world.CreateEntity(record.name);
    DirectionalLight light;
    light.azimuth_deg = record.azimuth_deg;
    light.elevation_deg = record.elevation_deg;
    light.intensity = record.intensity;
    light.active = record.active;
    world.Registry().emplace<DirectionalLight>(entity, light);
  }
  for (const scene::PointLightData &record : doc.point_lights) {
    const entt::entity entity = world.CreateEntity(record.name);
    PointLight light;
    light.color[0] = record.color[0];
    light.color[1] = record.color[1];
    light.color[2] = record.color[2];
    light.intensity = record.intensity;
    light.range = record.range;
    light.active = record.active;
    world.Registry().emplace<PointLight>(entity, light);
    world.Registry().get<LocalTransform>(entity) = FromTransformDto(record.transform);
    world.MarkTransformDirty(entity);
  }
  for (const scene::SpotLightData &record : doc.spot_lights) {
    const entt::entity entity = world.CreateEntity(record.name);
    SpotLight light;
    light.color[0] = record.color[0];
    light.color[1] = record.color[1];
    light.color[2] = record.color[2];
    light.intensity = record.intensity;
    light.range = record.range;
    light.inner_angle_deg = record.inner_angle_deg;
    light.outer_angle_deg = record.outer_angle_deg;
    light.active = record.active;
    world.Registry().emplace<SpotLight>(entity, light);
    world.Registry().get<LocalTransform>(entity) = FromTransformDto(record.transform);
    world.MarkTransformDirty(entity);
  }
  return true;
}

auto LoadJsonSceneText(World &world, AssetRegistry &assets, const std::string &path,
                       const std::string &text) -> bool {
  scene::SceneData doc{};
  const auto ec = glz::read<SceneReadOpts{}>(doc, text);
  if (ec) {
    vkr::log::Error("failed to parse scene '{}': {}", path, glz::format_error(ec, text));
    return false;
  }
  if (doc.version != scene::kFormatVersion) {
    vkr::log::Error("scene '{}': unsupported format version {} (expected {})", path,
                    doc.version, scene::kFormatVersion);
    return false;
  }
  return ApplySceneDto(world, assets, path, doc);
}

auto ReadFileText(const std::string &path, std::string &out) -> bool {
  std::FILE *file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    return false;
  }
  if (std::fseek(file, 0, SEEK_END) != 0) {
    std::fclose(file);
    return false;
  }
  const long size = std::ftell(file);
  if (size < 0) {
    std::fclose(file);
    return false;
  }
  std::rewind(file);
  out.resize(static_cast<std::size_t>(size));
  std::size_t read = 0;
  if (!out.empty()) {
    read = std::fread(out.data(), 1, out.size(), file);
  }
  std::fclose(file);
  return read == out.size();
}

auto WriteFileText(const std::string &path, std::string_view text) -> bool {
  std::FILE *file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) {
    return false;
  }
  const std::size_t written =
      text.empty() ? 0 : std::fwrite(text.data(), 1, text.size(), file);
  const bool closed = std::fclose(file) == 0;
  return written == text.size() && closed;
}

}  // namespace

auto SaveWorldScene(const World &world, const AssetRegistry &assets, const std::string &path)
    -> bool {
  const scene::SceneData doc = BuildSceneDto(world, assets);
  std::string json;
  const auto ec = glz::write<SceneWriteOpts{}>(doc, json);
  if (ec) {
    vkr::log::Error("failed to serialize scene '{}': {}", path, glz::format_error(ec, json));
    return false;
  }
  json.push_back('\n');
  if (!WriteFileText(path, json)) {
    vkr::log::Error("failed to open scene file for writing: '{}'", path);
    return false;
  }
  return true;
}

auto LoadWorldScene(World &world, AssetRegistry &assets, const std::string &path) -> bool {
  std::string text;
  if (!ReadFileText(path, text)) {
    vkr::log::Error("failed to open scene file: '{}'", path);
    return false;
  }
  if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
    vkr::log::Error("scene file is empty: '{}'", path);
    return false;
  }
  return LoadJsonSceneText(world, assets, path, text);
}

}  // namespace vkr
