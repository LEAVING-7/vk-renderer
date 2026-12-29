#pragma once

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "asset/AssetId.hpp"
#include "asset/ModelData.hpp"

namespace vkr {

// Asset registry: owns CPU-side model assets (glTF parse + texture decode) and
// their mesh/material/texture sub-asset ids. Loading can run synchronously or
// on a worker thread; Poll() publishes completed loads on the main thread and
// GPU uploads stay in RenderSync/RenderWorld. Unload releases CPU data; GPU
// resources are retired by RenderSync through the timeline deletion queue.
class AssetRegistry final {
 public:
  AssetRegistry() = default;
  AssetRegistry(const AssetRegistry &) = delete;
  auto operator=(const AssetRegistry &) -> AssetRegistry & = delete;
  ~AssetRegistry();

  void Shutdown();

  // Synchronous load (also decodes textures on the calling thread).
  auto LoadModel(const std::string &path) -> AssetId;

  // Asynchronous load on the registry worker thread. Poll() must be called on
  // the main thread to publish results.
  auto RequestLoad(const std::string &path) -> AssetId;
  void Poll();

  // Returns model ids whose state changed to Ready since the last call.
  auto TakeCompletedLoads() -> std::vector<AssetId>;

  // Removes CPU data and all sub-assets. Returns false if the asset is
  // missing or still loading.
  auto Unload(AssetId model) -> bool;

  // Releases CPU-side decoded textures and encoded image storage once GPU
  // uploads have been issued. Safe to call repeatedly.
  void ReleaseDecodedTextures(AssetId model);

  // Moves a mesh's CPU vertex/index arrays out for GPU upload, leaving the
  // model's arrays empty. Returns false if the model or mesh does not exist.
  auto TakeMeshGeometry(AssetId model, std::uint32_t mesh_index,
                        std::vector<Vertex> &vertices, std::vector<std::uint32_t> &indices)
      -> bool;

  [[nodiscard]]
  auto State(AssetId id) const -> AssetState;

  [[nodiscard]]
  auto Model(AssetId model) const -> const ModelData *;

  [[nodiscard]]
  auto ModelPath(AssetId model) const -> const std::string *;

  [[nodiscard]]
  auto ModelIds() const -> std::vector<AssetId>;

  [[nodiscard]]
  auto MeshId(AssetId model, std::uint32_t mesh_index) const -> AssetId;
  [[nodiscard]]
  auto MaterialId(AssetId model, std::uint32_t material_index) const -> AssetId;
  [[nodiscard]]
  auto TextureId(AssetId model, std::uint32_t texture_index) const -> AssetId;

  auto ResolveMesh(AssetId id, const ModelData *&model, std::uint32_t &mesh_index) const -> bool;
  auto ResolveMaterial(AssetId id, const ModelData *&model, std::uint32_t &material_index) const
      -> bool;
  auto ResolveTexture(AssetId id, const ModelData *&model, std::uint32_t &texture_index) const
      -> bool;

  [[nodiscard]]
  auto ModelIdFor(AssetId sub_asset) const -> AssetId;

 private:
  struct ModelEntry {
    AssetId id{};
    std::string path;
    AssetState state = AssetState::kMissing;
    std::shared_ptr<ModelData> data;
    std::vector<AssetId> mesh_ids;
    std::vector<AssetId> material_ids;
    std::vector<AssetId> texture_ids;
  };

  struct SubAssetRef {
    AssetId model{};
    AssetKind kind = AssetKind::kModel;
    std::uint32_t index = 0;
  };

  struct AsyncJob {
    AssetId id{};
    std::string path;
  };

  struct AsyncResult {
    AssetId id{};
    std::string path;
    std::shared_ptr<ModelData> data;
  };

  static auto CanonicalPath(const std::string &path) -> std::string;
  static auto MakeModelId(const std::string &canonical_path) -> AssetId;
  static auto DeriveSubAssetId(AssetId model, AssetKind kind, std::uint32_t index) -> AssetId;
  static auto LoadModelDataAndTextures(const std::string &path)
      -> std::shared_ptr<ModelData>;

  auto PublishModel(AssetId id, const std::string &path, std::shared_ptr<ModelData> data)
      -> void;
  void WorkerLoop();

  std::unordered_map<std::uint64_t, ModelEntry> models_;
  std::unordered_map<std::uint64_t, SubAssetRef> sub_assets_;
  std::vector<AssetId> completed_loads_;

  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<AsyncJob> queue_;
  std::vector<AsyncResult> results_;
  std::thread worker_;
  bool worker_started_ = false;
  bool stopping_ = false;
};

}  // namespace vkr
