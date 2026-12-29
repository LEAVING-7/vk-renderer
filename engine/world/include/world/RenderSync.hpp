#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "asset/AssetRegistry.hpp"
#include "render/RenderWorld.hpp"
#include "world/World.hpp"

#include <entt/entt.hpp>

namespace vkr {

// Sole bridge from World (ECS) to RenderWorld (renderer-facing handles):
// creates GPU textures/materials/meshes lazily per asset, maintains one
// RenderWorld instance per entity with MeshRenderer + RenderProxy, pushes dirty
// transforms/visibility, synchronizes directional lights, and releases GPU
// resources when entities or assets disappear.
class RenderSync final {
 public:
  RenderSync() = default;
  RenderSync(const RenderSync &) = delete;
  auto operator=(const RenderSync &) -> RenderSync & = delete;
  ~RenderSync() = default;

  // Synchronizes world state into render_world. `retire_timeline_value` is the
  // last submitted frame timeline value used to defer GPU resource releases.
  void Run(World &world, AssetRegistry &assets, RenderWorld &render_world,
           std::uint64_t retire_timeline_value);

  // Expands a selected entity subtree into its RenderWorld instance handles.
  void CollectOutlines(const World &world, entt::entity selected,
                       std::vector<InstanceHandle> &out) const;

  // Releases all GPU resources and clears internal bookkeeping.
  void Shutdown(RenderWorld &render_world);

 private:
  struct ModelGpu {
    std::vector<TextureHandle> textures;
    std::vector<MaterialHandle> materials;
    std::vector<MeshHandle> meshes;
    std::vector<bool> material_created;
  };

  struct ProxyRecord {
    InstanceHandle instance{};
    AssetId model{};
    AssetId mesh{};
    AssetId material_override{};
  };

  auto EnsureModelResources(const AssetRegistry &assets, RenderWorld &render_world,
                            AssetId model) -> ModelGpu *;
  auto EnsureMesh(const AssetRegistry &assets, RenderWorld &render_world, AssetId model,
                  ModelGpu &gpu, std::uint32_t mesh_index) -> MeshHandle;
  auto EnsureMaterial(AssetRegistry &assets, RenderWorld &render_world, AssetId material_id)
      -> MaterialHandle;

  std::unordered_map<std::uint64_t, ModelGpu> models_;
  std::unordered_map<entt::entity, ProxyRecord> proxies_;
  std::unordered_map<entt::entity, LightHandle> lights_;
};

}  // namespace vkr
