#include "world/Serialization.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "core/Log.hpp"

#include <glaze/json.hpp>

namespace vkr {
namespace scene_io {

// --- Glaze JSON scene document -------------------------------------------
// Glaze's compile-time reflection requires the reflected types to have
// external linkage, so the document DTOs live outside the anonymous namespace.

struct TransformDto {
  std::array<float, 3> translation{0.0F, 0.0F, 0.0F};
  std::array<float, 4> rotation{0.0F, 0.0F, 0.0F, 1.0F};  // x, y, z, w
  std::array<float, 3> scale{1.0F, 1.0F, 1.0F};
};

struct PrefabDto {
  std::string path;
  TransformDto transform;
};

struct DirectionalLightDto {
  std::string name = "Sun";
  float azimuth_deg = 40.0F;
  float elevation_deg = 55.0F;
  float intensity = 5.0F;
  bool active = true;
};

struct PointLightDto {
  std::string name = "PointLight";
  TransformDto transform;
  std::array<float, 3> color{1.0F, 1.0F, 1.0F};
  float intensity = 50.0F;
  float range = 10.0F;
  bool active = true;
};

struct SpotLightDto {
  std::string name = "SpotLight";
  TransformDto transform;
  std::array<float, 3> color{1.0F, 1.0F, 1.0F};
  float intensity = 80.0F;
  float range = 15.0F;
  float inner_angle_deg = 18.0F;
  float outer_angle_deg = 35.0F;
  bool active = true;
};

struct SceneDto {
  int version = 0;
  std::vector<PrefabDto> prefabs;
  std::vector<DirectionalLightDto> directional_lights;
  std::vector<PointLightDto> point_lights;
  std::vector<SpotLightDto> spot_lights;
};

struct SceneReadOpts : glz::opts {
  constexpr SceneReadOpts() {
    error_on_unknown_keys = false;
    error_on_missing_keys = false;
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

constexpr int kSceneFormatVersion = 3;

auto ToTransformDto(const LocalTransform &transform) -> TransformDto {
  return TransformDto{
      .translation = {transform.translation.x, transform.translation.y,
                      transform.translation.z},
      .rotation = {transform.rotation.x, transform.rotation.y, transform.rotation.z,
                   transform.rotation.w},
      .scale = {transform.scale.x, transform.scale.y, transform.scale.z},
  };
}

auto FromTransformDto(const TransformDto &dto) -> LocalTransform {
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

auto BuildSceneDto(const World &world, const AssetRegistry &assets) -> SceneDto {
  SceneDto doc;
  doc.version = kSceneFormatVersion;
  const entt::registry &registry = world.Registry();
  for (const entt::entity entity : registry.view<PrefabRoot>()) {
    const PrefabRoot &root = registry.get<PrefabRoot>(entity);
    const std::string *asset_path = assets.ModelPath(root.asset);
    if (asset_path == nullptr) {
      continue;
    }
    PrefabDto record;
    record.path = *asset_path;
    record.transform = ToTransformDto(EntityLocalTransformOrIdentity(registry, entity));
    doc.prefabs.push_back(std::move(record));
  }
  for (const entt::entity entity : registry.view<DirectionalLight>()) {
    const DirectionalLight &light = registry.get<DirectionalLight>(entity);
    DirectionalLightDto record;
    record.name = EntityNameOr(registry, entity, "Sun");
    record.azimuth_deg = light.azimuth_deg;
    record.elevation_deg = light.elevation_deg;
    record.intensity = light.intensity;
    record.active = light.active;
    doc.directional_lights.push_back(std::move(record));
  }
  for (const entt::entity entity : registry.view<PointLight>()) {
    const PointLight &light = registry.get<PointLight>(entity);
    PointLightDto record;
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
    SpotLightDto record;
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
                   const SceneDto &doc) -> bool {
  for (const PrefabDto &record : doc.prefabs) {
    const AssetId asset = assets.LoadModel(record.path);
    if (assets.State(asset) != AssetState::kReady) {
      vkr::log::Error("scene '{}': failed to load prefab '{}'", path, record.path);
      return false;
    }
    if (world.InstantiatePrefab(assets, asset, FromTransformDto(record.transform)) == entt::null) {
      return false;
    }
  }
  for (const DirectionalLightDto &record : doc.directional_lights) {
    const entt::entity entity = world.CreateEntity(record.name);
    DirectionalLight light;
    light.azimuth_deg = record.azimuth_deg;
    light.elevation_deg = record.elevation_deg;
    light.intensity = record.intensity;
    light.active = record.active;
    world.Registry().emplace<DirectionalLight>(entity, light);
  }
  for (const PointLightDto &record : doc.point_lights) {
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
  for (const SpotLightDto &record : doc.spot_lights) {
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
  SceneDto doc{};
  const auto ec = glz::read<SceneReadOpts{}>(doc, text);
  if (ec) {
    vkr::log::Error("failed to parse scene '{}': {}", path, glz::format_error(ec, text));
    return false;
  }
  if (doc.version <= 0) {
    vkr::log::Warning("scene '{}' has no version field; attempting best-effort load", path);
  } else if (doc.version > kSceneFormatVersion) {
    vkr::log::Warning("scene '{}' uses newer format version {}", path, doc.version);
  }
  return ApplySceneDto(world, assets, path, doc);
}

// --- Legacy v1/v2 line-based format (load-only compatibility) --------------

class LegacyTokens final {
 public:
  explicit LegacyTokens(std::string_view line) : line_(line) {}

  auto Next(std::string &out) -> bool {
    while (pos_ < line_.size() && (line_[pos_] == ' ' || line_[pos_] == '\t')) {
      ++pos_;
    }
    if (pos_ >= line_.size()) {
      return false;
    }
    out.clear();
    if (line_[pos_] == '"') {
      ++pos_;
      bool escaped = false;
      while (pos_ < line_.size()) {
        const char ch = line_[pos_++];
        if (escaped) {
          out.push_back(ch);
          escaped = false;
        } else if (ch == '\\') {
          escaped = true;
        } else if (ch == '"') {
          return true;
        } else {
          out.push_back(ch);
        }
      }
      return false;
    }
    const std::size_t start = pos_;
    while (pos_ < line_.size() && line_[pos_] != ' ' && line_[pos_] != '\t') {
      ++pos_;
    }
    out.assign(line_.substr(start, pos_ - start));
    return true;
  }

  auto NextFloat(float &out) -> bool {
    std::string token;
    if (!Next(token)) {
      return false;
    }
    const char *begin = token.data();
    const char *end = begin + token.size();
    const auto result = std::from_chars(begin, end, out);
    return result.ec == std::errc{} && result.ptr == end;
  }

  auto NextInt(int &out) -> bool {
    std::string token;
    if (!Next(token)) {
      return false;
    }
    const char *begin = token.data();
    const char *end = begin + token.size();
    const auto result = std::from_chars(begin, end, out);
    return result.ec == std::errc{} && result.ptr == end;
  }

 private:
  std::string_view line_;
  std::size_t pos_ = 0;
};

auto ReadLegacyTransform(LegacyTokens &tokens, LocalTransform &transform) -> bool {
  return tokens.NextFloat(transform.translation.x)
         && tokens.NextFloat(transform.translation.y)
         && tokens.NextFloat(transform.translation.z)
         && tokens.NextFloat(transform.rotation.x)
         && tokens.NextFloat(transform.rotation.y)
         && tokens.NextFloat(transform.rotation.z)
         && tokens.NextFloat(transform.rotation.w)
         && tokens.NextFloat(transform.scale.x)
         && tokens.NextFloat(transform.scale.y)
         && tokens.NextFloat(transform.scale.z);
}

auto LoadLegacySceneText(World &world, AssetRegistry &assets, const std::string &path,
                         std::string_view text) -> bool {
  struct PrefabRecord {
    std::string path;
    LocalTransform transform;
  };
  struct LightRecord {
    std::string name;
    DirectionalLight light;
  };
  struct PointLightRecord {
    std::string name;
    LocalTransform transform;
    PointLight light;
  };
  struct SpotLightRecord {
    std::string name;
    LocalTransform transform;
    SpotLight light;
  };
  std::vector<PrefabRecord> prefabs;
  std::vector<LightRecord> lights;
  std::vector<PointLightRecord> point_lights;
  std::vector<SpotLightRecord> spot_lights;
  int version = 0;
  std::size_t offset = 0;
  while (offset < text.size()) {
    const std::size_t newline = text.find('\n', offset);
    std::string_view line = newline == std::string_view::npos
                                ? text.substr(offset)
                                : text.substr(offset, newline - offset);
    offset = newline == std::string_view::npos ? text.size() : newline + 1;
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    if (line.empty() || line.front() == '#') {
      continue;
    }
    LegacyTokens tokens(line);
    std::string tag;
    if (!tokens.Next(tag)) {
      continue;
    }
    if (tag == "vkrscene") {
      if (!tokens.NextInt(version)) {
        version = 0;
      } else if (version > 2) {
        vkr::log::Warning("legacy scene '{}' uses newer format version {}", path, version);
      }
    } else if (tag == "prefab") {
      PrefabRecord record;
      if (!tokens.Next(record.path)) {
        continue;
      }
      LocalTransform fallback;
      record.transform = fallback;
      if (!ReadLegacyTransform(tokens, record.transform)) {
        record.transform = fallback;
      }
      prefabs.push_back(std::move(record));
    } else if (tag == "directional_light") {
      LightRecord record;
      if (!tokens.Next(record.name)) {
        continue;
      }
      int active = 1;
      const bool ok = tokens.NextFloat(record.light.azimuth_deg)
                      && tokens.NextFloat(record.light.elevation_deg)
                      && tokens.NextFloat(record.light.intensity) && tokens.NextInt(active);
      if (!ok) {
        record.name = "Sun";
        record.light = DirectionalLight{};
      } else {
        record.light.active = active != 0;
      }
      lights.push_back(std::move(record));
    } else if (tag == "point_light") {
      PointLightRecord record;
      if (!tokens.Next(record.name)) {
        continue;
      }
      int active = 1;
      const bool ok = ReadLegacyTransform(tokens, record.transform)
                      && tokens.NextFloat(record.light.color[0])
                      && tokens.NextFloat(record.light.color[1])
                      && tokens.NextFloat(record.light.color[2])
                      && tokens.NextFloat(record.light.intensity)
                      && tokens.NextFloat(record.light.range) && tokens.NextInt(active);
      if (!ok) {
        record.name = "PointLight";
        record.transform = LocalTransform{};
        record.light = PointLight{};
      } else {
        record.light.active = active != 0;
      }
      point_lights.push_back(std::move(record));
    } else if (tag == "spot_light") {
      SpotLightRecord record;
      if (!tokens.Next(record.name)) {
        continue;
      }
      int active = 1;
      const bool ok = ReadLegacyTransform(tokens, record.transform)
                      && tokens.NextFloat(record.light.color[0])
                      && tokens.NextFloat(record.light.color[1])
                      && tokens.NextFloat(record.light.color[2])
                      && tokens.NextFloat(record.light.intensity)
                      && tokens.NextFloat(record.light.range)
                      && tokens.NextFloat(record.light.inner_angle_deg)
                      && tokens.NextFloat(record.light.outer_angle_deg) && tokens.NextInt(active);
      if (!ok) {
        record.name = "SpotLight";
        record.transform = LocalTransform{};
        record.light = SpotLight{};
      } else {
        record.light.active = active != 0;
      }
      spot_lights.push_back(std::move(record));
    }
    // Unknown records are intentionally ignored.
  }
  if (version <= 0) {
    vkr::log::Warning("scene '{}' has no version header; attempting best-effort load", path);
  }
  for (const PrefabRecord &record : prefabs) {
    const AssetId asset = assets.LoadModel(record.path);
    if (assets.State(asset) != AssetState::kReady) {
      vkr::log::Error("scene '{}': failed to load prefab '{}'", path, record.path);
      return false;
    }
    if (world.InstantiatePrefab(assets, asset, record.transform) == entt::null) {
      return false;
    }
  }
  for (const LightRecord &record : lights) {
    const entt::entity entity = world.CreateEntity(record.name);
    world.Registry().emplace<DirectionalLight>(entity, record.light);
  }
  for (const PointLightRecord &record : point_lights) {
    const entt::entity entity = world.CreateEntity(record.name);
    world.Registry().emplace<PointLight>(entity, record.light);
    world.Registry().get<LocalTransform>(entity) = record.transform;
    world.MarkTransformDirty(entity);
  }
  for (const SpotLightRecord &record : spot_lights) {
    const entt::entity entity = world.CreateEntity(record.name);
    world.Registry().emplace<SpotLight>(entity, record.light);
    world.Registry().get<LocalTransform>(entity) = record.transform;
    world.MarkTransformDirty(entity);
  }
  return true;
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
  const SceneDto doc = BuildSceneDto(world, assets);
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
  const std::size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) {
    vkr::log::Error("scene file is empty: '{}'", path);
    return false;
  }
  if (text[first] == '{') {
    return LoadJsonSceneText(world, assets, path, text);
  }
  return LoadLegacySceneText(world, assets, path, text);
}

}  // namespace vkr
