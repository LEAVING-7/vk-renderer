#include "world/Serialization.hpp"

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/Log.hpp"

namespace vkr {
namespace {

constexpr int kSceneFormatVersion = 1;

auto Quote(const std::string &text) -> std::string {
  std::string out = "\"";
  for (const char ch : text) {
    if (ch == '"' || ch == '\\') {
      out.push_back('\\');
    }
    out.push_back(ch);
  }
  out.push_back('"');
  return out;
}

auto ReadQuoted(std::istringstream &stream, std::string &out) -> bool {
  stream >> std::ws;
  if (stream.peek() != '"') {
    return static_cast<bool>(stream >> out);
  }
  stream.get();
  out.clear();
  bool escaped = false;
  for (char ch = 0; stream.get(ch);) {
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

}  // namespace

auto SaveWorldScene(const World &world, const AssetRegistry &assets, const std::string &path)
    -> bool {
  std::ofstream file(path, std::ios::trunc);
  if (!file) {
    vkr::log::Error("failed to open scene file for writing: '{}'", path);
    return false;
  }
  file << "vkrscene " << kSceneFormatVersion << "\n";
  const entt::registry &registry = world.Registry();
  for (const entt::entity entity : registry.view<PrefabRoot>()) {
    const PrefabRoot &root = registry.get<PrefabRoot>(entity);
    const std::string *asset_path = assets.ModelPath(root.asset);
    if (asset_path == nullptr) {
      continue;
    }
    LocalTransform transform;
    if (const LocalTransform *local = registry.try_get<LocalTransform>(entity);
        local != nullptr) {
      transform = *local;
    }
    file << "prefab " << Quote(*asset_path) << ' ' << transform.translation.x << ' '
         << transform.translation.y << ' ' << transform.translation.z << ' ' << transform.rotation.x
         << ' ' << transform.rotation.y << ' ' << transform.rotation.z << ' '
         << transform.rotation.w << ' ' << transform.scale.x << ' ' << transform.scale.y << ' '
         << transform.scale.z << "\n";
  }
  for (const entt::entity entity : registry.view<DirectionalLight>()) {
    const DirectionalLight &light = registry.get<DirectionalLight>(entity);
    std::string name = "Sun";
    if (const Name *name_component = registry.try_get<Name>(entity); name_component != nullptr) {
      name = name_component->value;
    }
    file << "directional_light " << Quote(name) << ' ' << light.azimuth_deg << ' '
         << light.elevation_deg << ' ' << light.intensity << ' ' << (light.active ? 1 : 0) << "\n";
  }
  return static_cast<bool>(file);
}

auto LoadWorldScene(World &world, AssetRegistry &assets, const std::string &path) -> bool {
  std::ifstream file(path);
  if (!file) {
    vkr::log::Error("failed to open scene file: '{}'", path);
    return false;
  }
  struct PrefabRecord {
    std::string path;
    LocalTransform transform;
  };
  struct LightRecord {
    std::string name;
    DirectionalLight light;
  };
  std::vector<PrefabRecord> prefabs;
  std::vector<LightRecord> lights;
  int version = 0;
  std::string line;
  while (std::getline(file, line)) {
    if (line.empty() || line[0] == '#') {
      continue;
    }
    std::istringstream stream(line);
    std::string tag;
    stream >> tag;
    if (tag == "vkrscene") {
      stream >> version;
      if (version > kSceneFormatVersion) {
        vkr::log::Warning("scene '{}' uses newer format version {}", path, version);
      }
    } else if (tag == "prefab") {
      PrefabRecord record;
      if (!ReadQuoted(stream, record.path)) {
        continue;
      }
      LocalTransform fallback;
      record.transform = fallback;
      stream >> record.transform.translation.x >> record.transform.translation.y >>
          record.transform.translation.z >> record.transform.rotation.x >>
          record.transform.rotation.y >> record.transform.rotation.z >>
          record.transform.rotation.w >> record.transform.scale.x >> record.transform.scale.y >>
          record.transform.scale.z;
      if (!stream) {
        record.transform = fallback;
      }
      prefabs.push_back(std::move(record));
    } else if (tag == "directional_light") {
      LightRecord record;
      if (!ReadQuoted(stream, record.name)) {
        continue;
      }
      stream >> record.light.azimuth_deg >> record.light.elevation_deg >> record.light.intensity;
      int active = 1;
      stream >> active;
      record.light.active = active != 0;
      if (!stream) {
        record.name = "Sun";
        record.light = DirectionalLight{};
      }
      lights.push_back(std::move(record));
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
  return true;
}

}  // namespace vkr
