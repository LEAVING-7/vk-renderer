#include "asset/AssetRegistry.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <utility>

#include "asset/GltfLoader.hpp"
#include "asset/TextureLoader.hpp"
#include "core/Log.hpp"

namespace vkr {
namespace {

constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

auto FnvMix(std::uint64_t hash, std::uint64_t value) -> std::uint64_t {
  for (int byte = 0; byte < 8; ++byte) {
    hash ^= (value >> (byte * 8)) & 0xffU;
    hash *= kFnvPrime;
  }
  return hash;
}

auto FnvString(const std::string &text) -> std::uint64_t {
  std::uint64_t hash = kFnvOffset;
  for (const unsigned char byte : text) {
    hash ^= byte;
    hash *= kFnvPrime;
  }
  return hash;
}

}  // namespace

AssetRegistry::~AssetRegistry() { Shutdown(); }

void AssetRegistry::Shutdown() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  cv_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
  worker_started_ = false;
  stopping_ = false;
  queue_.clear();
  results_.clear();
  models_.clear();
  sub_assets_.clear();
  completed_loads_.clear();
}

auto AssetRegistry::CanonicalPath(const std::string &path) -> std::string {
  std::error_code error;
  std::filesystem::path absolute = std::filesystem::absolute(path, error);
  if (error) {
    absolute = std::filesystem::path(path);
  }
  std::string text = absolute.lexically_normal().generic_string();
#if defined(_WIN32)
  // Windows file systems are case-insensitive, so normalize case there only.
  // Case-sensitive platforms keep the path verbatim to avoid colliding
  // distinct files that differ only by case.
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
#endif
  return text;
}

auto AssetRegistry::MakeModelId(const std::string &canonical_path) -> AssetId {
  std::uint64_t hash = FnvString(canonical_path);
  if (hash == 0) {
    hash = 1;
  }
  return AssetId{.value = hash};
}

auto AssetRegistry::DeriveSubAssetId(AssetId model, AssetKind kind, std::uint32_t index) -> AssetId {
  std::uint64_t hash = FnvMix(kFnvOffset, model.value);
  hash = FnvMix(hash, static_cast<std::uint64_t>(kind) + 0x9e3779b97f4a7c15ULL);
  hash = FnvMix(hash, static_cast<std::uint64_t>(index) + 1ULL);
  if (hash == 0) {
    hash = 1;
  }
  return AssetId{.value = hash};
}

auto AssetRegistry::LoadModelDataAndTextures(const std::string &path)
    -> std::shared_ptr<ModelData> {
  std::unique_ptr<ModelData> loaded = LoadModelData(path);
  if (loaded == nullptr) {
    return nullptr;
  }
  std::shared_ptr<ModelData> model(std::move(loaded));
  std::vector<bool> texture_needs_srgb(model->textures.size(), false);
  for (const Material &material : model->materials) {
    if (material.base_texture >= 0
        && static_cast<std::size_t>(material.base_texture) < texture_needs_srgb.size()) {
      texture_needs_srgb[static_cast<std::size_t>(material.base_texture)] = true;
    }
    if (material.emissive_texture >= 0
        && static_cast<std::size_t>(material.emissive_texture) < texture_needs_srgb.size()) {
      texture_needs_srgb[static_cast<std::size_t>(material.emissive_texture)] = true;
    }
  }
  model->decoded_textures.resize(model->textures.size());
  for (std::size_t i = 0; i < model->textures.size(); ++i) {
    const std::int32_t image_index = model->textures[i].image;
    if (image_index < 0 || static_cast<std::size_t>(image_index) >= model->images.size()) {
      continue;
    }
    const Image &image = model->images[static_cast<std::size_t>(image_index)];
    if (image.encoded.empty()) {
      continue;
    }
    model->decoded_textures[i] =
        LoadTextureData(image.encoded, texture_needs_srgb[i], image.name);
  }
  return model;
}

void AssetRegistry::PublishModel(AssetId id, const std::string &path,
                                 std::shared_ptr<ModelData> data) {
  ModelEntry &entry = models_[id.value];
  entry.id = id;
  entry.path = path;
  entry.state = data != nullptr ? AssetState::kReady : AssetState::kFailed;
  entry.data = std::move(data);
  entry.mesh_ids.clear();
  entry.material_ids.clear();
  entry.texture_ids.clear();
  if (entry.data != nullptr) {
    const std::uint32_t mesh_count = static_cast<std::uint32_t>(entry.data->meshes.size());
    const std::uint32_t material_count =
        static_cast<std::uint32_t>(entry.data->materials.size());
    const std::uint32_t texture_count = static_cast<std::uint32_t>(entry.data->textures.size());
    entry.mesh_ids.reserve(mesh_count);
    for (std::uint32_t i = 0; i < mesh_count; ++i) {
      const AssetId sub = DeriveSubAssetId(id, AssetKind::kMesh, i);
      entry.mesh_ids.push_back(sub);
      sub_assets_[sub.value] = SubAssetRef{.model = id, .kind = AssetKind::kMesh, .index = i};
    }
    entry.material_ids.reserve(material_count);
    for (std::uint32_t i = 0; i < material_count; ++i) {
      const AssetId sub = DeriveSubAssetId(id, AssetKind::kMaterial, i);
      entry.material_ids.push_back(sub);
      sub_assets_[sub.value] = SubAssetRef{.model = id, .kind = AssetKind::kMaterial, .index = i};
    }
    entry.texture_ids.reserve(texture_count);
    for (std::uint32_t i = 0; i < texture_count; ++i) {
      const AssetId sub = DeriveSubAssetId(id, AssetKind::kTexture, i);
      entry.texture_ids.push_back(sub);
      sub_assets_[sub.value] = SubAssetRef{.model = id, .kind = AssetKind::kTexture, .index = i};
    }
    completed_loads_.push_back(id);
  }
}

auto AssetRegistry::LoadModel(const std::string &path) -> AssetId {
  const std::string canonical = CanonicalPath(path);
  const AssetId id = MakeModelId(canonical);
  if (const auto it = models_.find(id.value);
      it != models_.end() && it->second.state == AssetState::kReady) {
    return id;
  }
  std::shared_ptr<ModelData> data = LoadModelDataAndTextures(path);
  PublishModel(id, path, std::move(data));
  return id;
}

auto AssetRegistry::RequestLoad(const std::string &path) -> AssetId {
  const std::string canonical = CanonicalPath(path);
  const AssetId id = MakeModelId(canonical);
  if (const auto it = models_.find(id.value);
      it != models_.end()
      && (it->second.state == AssetState::kReady || it->second.state == AssetState::kLoading)) {
    return id;
  }
  ModelEntry &entry = models_[id.value];
  entry.id = id;
  entry.path = path;
  entry.state = AssetState::kLoading;
  {
    const std::lock_guard lock(mutex_);
    queue_.push_back(AsyncJob{.id = id, .path = path});
    if (!worker_started_) {
      worker_ = std::thread([this]() { WorkerLoop(); });
      worker_started_ = true;
    }
  }
  cv_.notify_one();
  return id;
}

void AssetRegistry::WorkerLoop() {
  for (;;) {
    AsyncJob job;
    {
      std::unique_lock lock(mutex_);
      cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
      if (stopping_ && queue_.empty()) {
        return;
      }
      job = std::move(queue_.front());
      queue_.pop_front();
    }
    AsyncResult result;
    result.id = job.id;
    result.path = job.path;
    result.data = LoadModelDataAndTextures(job.path);
    {
      const std::lock_guard lock(mutex_);
      results_.push_back(std::move(result));
    }
  }
}

void AssetRegistry::Poll() {
  std::vector<AsyncResult> ready;
  {
    const std::lock_guard lock(mutex_);
    ready.swap(results_);
  }
  for (AsyncResult &result : ready) {
    PublishModel(result.id, result.path, std::move(result.data));
  }
}

auto AssetRegistry::TakeCompletedLoads() -> std::vector<AssetId> {
  std::vector<AssetId> out;
  out.swap(completed_loads_);
  return out;
}

auto AssetRegistry::Unload(AssetId model) -> bool {
  const auto it = models_.find(model.value);
  if (it == models_.end() || it->second.state == AssetState::kLoading) {
    return false;
  }
  for (const AssetId id : it->second.mesh_ids) {
    sub_assets_.erase(id.value);
  }
  for (const AssetId id : it->second.material_ids) {
    sub_assets_.erase(id.value);
  }
  for (const AssetId id : it->second.texture_ids) {
    sub_assets_.erase(id.value);
  }
  models_.erase(it);
  return true;
}

void AssetRegistry::ReleaseDecodedTextures(AssetId model) {
  const auto it = models_.find(model.value);
  if (it == models_.end() || it->second.state != AssetState::kReady
      || it->second.data == nullptr) {
    return;
  }
  ModelData &data = *it->second.data;
  data.decoded_textures.clear();
  for (Image &image : data.images) {
    image.encoded = {};
    image.mapping.reset();
    image.owned_bytes.reset();
  }
}

auto AssetRegistry::TakeMeshGeometry(AssetId model, std::uint32_t mesh_index,
                                     std::vector<Vertex> &vertices,
                                     std::vector<std::uint32_t> &indices) -> bool {
  const auto it = models_.find(model.value);
  if (it == models_.end() || it->second.state != AssetState::kReady
      || it->second.data == nullptr || mesh_index >= it->second.data->meshes.size()) {
    return false;
  }
  Mesh &mesh = it->second.data->meshes[mesh_index];
  vertices = std::move(mesh.vertices);
  indices = std::move(mesh.indices);
  mesh.vertices.clear();
  mesh.indices.clear();
  return true;
}

auto AssetRegistry::State(AssetId id) const -> AssetState {
  if (const auto it = models_.find(id.value); it != models_.end()) {
    return it->second.state;
  }
  if (const auto sub = sub_assets_.find(id.value); sub != sub_assets_.end()) {
    return State(sub->second.model);
  }
  return AssetState::kMissing;
}

auto AssetRegistry::Model(AssetId model) const -> const ModelData * {
  const auto it = models_.find(model.value);
  if (it == models_.end() || it->second.state != AssetState::kReady) {
    return nullptr;
  }
  return it->second.data.get();
}

auto AssetRegistry::ModelPath(AssetId model) const -> const std::string * {
  const auto it = models_.find(model.value);
  return it == models_.end() ? nullptr : &it->second.path;
}

auto AssetRegistry::ModelIds() const -> std::vector<AssetId> {
  std::vector<AssetId> ids;
  ids.reserve(models_.size());
  for (const auto &[key, entry] : models_) {
    static_cast<void>(key);
    ids.push_back(entry.id);
  }
  return ids;
}

auto AssetRegistry::MeshId(AssetId model, std::uint32_t mesh_index) const -> AssetId {
  return DeriveSubAssetId(model, AssetKind::kMesh, mesh_index);
}

auto AssetRegistry::MaterialId(AssetId model, std::uint32_t material_index) const -> AssetId {
  return DeriveSubAssetId(model, AssetKind::kMaterial, material_index);
}

auto AssetRegistry::TextureId(AssetId model, std::uint32_t texture_index) const -> AssetId {
  return DeriveSubAssetId(model, AssetKind::kTexture, texture_index);
}

auto AssetRegistry::ResolveMesh(AssetId id, const ModelData *&model, std::uint32_t &mesh_index) const
    -> bool {
  const auto it = sub_assets_.find(id.value);
  if (it == sub_assets_.end() || it->second.kind != AssetKind::kMesh) {
    return false;
  }
  const ModelData *data = Model(it->second.model);
  if (data == nullptr || it->second.index >= data->meshes.size()) {
    return false;
  }
  model = data;
  mesh_index = it->second.index;
  return true;
}

auto AssetRegistry::ResolveMaterial(AssetId id, const ModelData *&model,
                                    std::uint32_t &material_index) const -> bool {
  const auto it = sub_assets_.find(id.value);
  if (it == sub_assets_.end() || it->second.kind != AssetKind::kMaterial) {
    return false;
  }
  const ModelData *data = Model(it->second.model);
  if (data == nullptr || it->second.index >= data->materials.size()) {
    return false;
  }
  model = data;
  material_index = it->second.index;
  return true;
}

auto AssetRegistry::ResolveTexture(AssetId id, const ModelData *&model,
                                   std::uint32_t &texture_index) const -> bool {
  const auto it = sub_assets_.find(id.value);
  if (it == sub_assets_.end() || it->second.kind != AssetKind::kTexture) {
    return false;
  }
  const ModelData *data = Model(it->second.model);
  if (data == nullptr || it->second.index >= data->textures.size()) {
    return false;
  }
  model = data;
  texture_index = it->second.index;
  return true;
}

auto AssetRegistry::ModelIdFor(AssetId sub_asset) const -> AssetId {
  if (const auto it = models_.find(sub_asset.value); it != models_.end()) {
    return it->second.id;
  }
  if (const auto it = sub_assets_.find(sub_asset.value); it != sub_assets_.end()) {
    return it->second.model;
  }
  return {};
}

}  // namespace vkr
