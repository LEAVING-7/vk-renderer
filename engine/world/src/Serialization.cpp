#include "world/Serialization.hpp"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

auto ValidateFloatVector(const std::vector<float> &values, std::size_t expected_size,
                         std::string_view label, std::string &error) -> bool {
  if (values.size() != expected_size) {
    error = std::format("{} must contain exactly {} values", label, expected_size);
    return false;
  }
  for (const float value : values) {
    if (!std::isfinite(value)) {
      error = std::format("{} values must be finite", label);
      return false;
    }
  }
  return true;
}

auto ValidateTransform(const scene::TransformData &transform, std::string_view label,
                       std::string &error) -> bool {
  if (!ValidateFloatVector(transform.translation, 3, std::format("{}.translation", label),
                           error)) {
    return false;
  }
  if (!ValidateFloatVector(transform.rotation, 4, std::format("{}.rotation", label), error)) {
    return false;
  }
  return ValidateFloatVector(transform.scale, 3, std::format("{}.scale", label), error);
}

auto ValidateSceneData(const scene::SceneData &doc, std::string &error) -> bool {
  for (std::size_t i = 0; i < doc.prefabs.size(); ++i) {
    if (!ValidateTransform(doc.prefabs[i].transform,
                           std::format("prefabs[{}].transform", i), error)) {
      return false;
    }
  }
  for (std::size_t i = 0; i < doc.directional_lights.size(); ++i) {
    const scene::DirectionalLightData &light = doc.directional_lights[i];
    if (!std::isfinite(light.azimuth_deg) || !std::isfinite(light.elevation_deg)) {
      error = std::format("directional_lights[{}] angles must be finite", i);
      return false;
    }
    if (!std::isfinite(light.intensity) || light.intensity < 0.0F) {
      error = std::format("directional_lights[{}].intensity must be >= 0", i);
      return false;
    }
  }
  for (std::size_t i = 0; i < doc.point_lights.size(); ++i) {
    const scene::PointLightData &light = doc.point_lights[i];
    if (!ValidateTransform(light.transform, std::format("point_lights[{}].transform", i),
                           error)) {
      return false;
    }
    if (!ValidateFloatVector(light.color, 3, std::format("point_lights[{}].color", i),
                             error)) {
      return false;
    }
    if (!std::isfinite(light.intensity) || light.intensity < 0.0F) {
      error = std::format("point_lights[{}].intensity must be >= 0", i);
      return false;
    }
    if (!std::isfinite(light.range) || !(light.range > 0.0F)) {
      error = std::format("point_lights[{}].range must be > 0", i);
      return false;
    }
  }
  for (std::size_t i = 0; i < doc.spot_lights.size(); ++i) {
    const scene::SpotLightData &light = doc.spot_lights[i];
    if (!ValidateTransform(light.transform, std::format("spot_lights[{}].transform", i),
                           error)) {
      return false;
    }
    if (!ValidateFloatVector(light.color, 3, std::format("spot_lights[{}].color", i),
                             error)) {
      return false;
    }
    if (!std::isfinite(light.intensity) || light.intensity < 0.0F) {
      error = std::format("spot_lights[{}].intensity must be >= 0", i);
      return false;
    }
    if (!std::isfinite(light.range) || !(light.range > 0.0F)) {
      error = std::format("spot_lights[{}].range must be > 0", i);
      return false;
    }
    const auto valid_angle = [](float angle) {
      return std::isfinite(angle) && angle >= 0.0F && angle <= 179.0F;
    };
    if (!valid_angle(light.inner_angle_deg) || !valid_angle(light.outer_angle_deg)) {
      error = std::format("spot_lights[{}] cone angles must be within [0, 179] degrees", i);
      return false;
    }
    if (light.inner_angle_deg > light.outer_angle_deg) {
      error = std::format("spot_lights[{}].inner_angle_deg must be <= outer_angle_deg", i);
      return false;
    }
  }
  return true;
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
  // Lights owned by a prefab node are recreated from the prefab's glTF on load;
  // serializing them again would duplicate them.
  for (const entt::entity entity : registry.view<DirectionalLight>()) {
    if (registry.all_of<PrefabNode>(entity)) {
      continue;
    }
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
    if (registry.all_of<PrefabNode>(entity)) {
      continue;
    }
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
    if (registry.all_of<PrefabNode>(entity)) {
      continue;
    }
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
  // Preload every prefab before touching the world so a failed load cannot
  // leave a partially instantiated scene behind.
  std::vector<AssetId> prefab_assets;
  prefab_assets.reserve(doc.prefabs.size());
  for (const scene::PrefabData &record : doc.prefabs) {
    const AssetId asset = assets.LoadModel(record.path);
    if (assets.State(asset) != AssetState::kReady) {
      vkr::log::Error("scene '{}': failed to load prefab '{}'", path, record.path);
      return false;
    }
    prefab_assets.push_back(asset);
  }

  std::vector<entt::entity> created_roots;
  created_roots.reserve(doc.prefabs.size());
  const auto rollback = [&world, &created_roots]() {
    for (const entt::entity root : created_roots) {
      world.DestroyEntity(root);
    }
  };
  for (std::size_t i = 0; i < doc.prefabs.size(); ++i) {
    const entt::entity root = world.InstantiatePrefab(
        assets, prefab_assets[i], FromTransformDto(doc.prefabs[i].transform));
    if (root == entt::null) {
      rollback();
      return false;
    }
    created_roots.push_back(root);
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
  std::string validation_error;
  if (!ValidateSceneData(doc, validation_error)) {
    vkr::log::Error("scene '{}': {}", path, validation_error);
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
