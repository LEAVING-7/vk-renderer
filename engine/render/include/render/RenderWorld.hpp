#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <vector>

#include "asset/ModelData.hpp"
#include "asset/TextureLoader.hpp"
#include "core/DeletionQueue.hpp"
#include "core/Handle.hpp"
#include "core/RangeAllocator.hpp"
#include "gpu/BindlessResources.hpp"
#include "gpu/GpuCommon.hpp"
#include "gpu/MaterialTable.hpp"
#include "render/Material.hpp"
#include "render/ShaderLayout.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"

#include <volk.h>

#include <glm/glm.hpp>

namespace vkr {

class GpuContext;
struct SamplerCache;

// Uploaded texture (image + view) plus its bindless handles. Sampler objects
// are shared through RenderWorld's sampler cache keyed by sampler parameters.
struct GpuTexture {
  vkw::Image image;
  vkw::ImageView view;
  bool valid = false;
  BindlessResources::SampledHandle bindless_image{};
  BindlessResources::SamplerHandle bindless_sampler{};

  [[nodiscard]]
  auto BindlessImageIndex() const -> std::uint32_t {
    return bindless_image ? bindless_image.index : 0U;
  }

  [[nodiscard]]
  auto BindlessSamplerIndex() const -> std::uint32_t {
    return bindless_sampler ? bindless_sampler.index : 0U;
  }
};

struct MeshTag {};

struct MaterialTag {};

struct TextureTag {};

struct InstanceTag {};

struct LightTag {};

using MeshHandle = Handle<MeshTag>;
using MaterialHandle = Handle<MaterialTag>;
using TextureHandle = Handle<TextureTag>;
using InstanceHandle = Handle<InstanceTag>;
using LightHandle = Handle<LightTag>;

// Renderer-facing resource descriptions. They contain only asset/CPU data and
// handles; render never sees world entities or asset registry internals.

struct MaterialDesc {
  float base_color[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  float emissive[3] = {0.0F, 0.0F, 0.0F};
  float metallic = 1.0F;
  float roughness = 1.0F;
  float alpha_cutoff = 0.5F;
  float normal_scale = 1.0F;
  float dielectric_f0[3] = {0.04F, 0.04F, 0.04F};
  float clearcoat = 0.0F;
  float clearcoat_roughness = 0.0F;
  float occlusion_strength = 1.0F;
  AlphaMode alpha_mode = AlphaMode::kOpaque;
  bool double_sided = false;
  bool unlit = false;
  TextureHandle base_texture{};
  TextureHandle metalrough_texture{};
  TextureHandle normal_texture{};
  TextureHandle emissive_texture{};
  TextureHandle occlusion_texture{};
};

// One primitive inside MeshDesc. `first_index` is relative to the mesh's own
// index array (indices are rebased into the shared arena when committed).
struct MeshPrimitiveDesc {
  std::uint32_t first_index = 0;
  std::uint32_t index_count = 0;
  MaterialHandle material{};
  float bounds_min[3] = {};
  float bounds_max[3] = {};
  bool has_bounds = false;
  bool excluded_from_fit = false;
};

struct MeshDesc {
  std::span<const Vertex> vertices;
  std::span<const std::uint32_t> indices;
  std::span<const MeshPrimitiveDesc> primitives;
};

struct InstanceDesc {
  MeshHandle mesh{};
  MaterialHandle material_override{};
  glm::mat4 transform{1.0F};
  glm::vec4 custom{0.0F};  // per-object material parameters
  bool visible = true;
};

// Bindless indices resolved for a texture, used to fill custom material
// parameter blocks that reference textures.
struct TextureBinding {
  std::uint32_t image_index = 0;
  std::uint32_t sampler_index = 0;
  bool valid = false;
};

enum class LightType : std::uint32_t {
  kDirectional = 0,
  kPoint = 1,
  kSpot = 2,
};

struct LightDesc {
  LightType type = LightType::kDirectional;
  // Directional: direction from the surface towards the light. Spot: direction
  // the light emits towards (its world-space forward axis).
  glm::vec3 direction{0.368F, 0.819F, 0.439F};
  glm::vec3 color{1.0F, 1.0F, 1.0F};
  float intensity = 5.0F;
  // Point/spot world-space position and attenuation cutoff distance.
  glm::vec3 position{0.0F};
  float range = 10.0F;
  // Spot cone half-angles in degrees (inner <= outer).
  float inner_cone_deg = 18.0F;
  float outer_cone_deg = 35.0F;
};

// Converts one render-world light into the GPU local light layout. Returns
// false for directional lights and for lights with zero intensity or range.
auto PackLightData(const LightDesc &desc, GpuLightData &out) -> bool;

// Renderer-side scene: owns uploaded textures (shared sampler cache),
// per-material global table entries, instances, lights, the persistent
// object/visibility buffers consumed by GPU culling, and a single shared
// vertex/index arena managed by RangeAllocator with budgeted frame uploads.
// It knows nothing about ECS entities or the asset registry; RenderSync
// translates world state into the handle-based API below.
class RenderWorld final {
 public:
  static constexpr std::uint32_t kFrameSlots = 2;
  static constexpr std::uint32_t kVisibilityBufferCount = 2;

  RenderWorld() = default;
  RenderWorld(const RenderWorld &) = delete;
  auto operator=(const RenderWorld &) -> RenderWorld & = delete;
  ~RenderWorld();

  auto Init(GpuContext &context) -> bool;
  void Shutdown();

  // --- Resource creation / destruction ------------------------------------
  auto CreateTexture(const TextureData &data, const Sampler &sampler) -> TextureHandle;
  void DestroyTexture(TextureHandle handle, std::uint64_t retire_timeline_value);

  // Built-in PBR material (parameter block described by MaterialDesc).
  auto CreateMaterial(const MaterialDesc &desc) -> MaterialHandle;
  // Generic material of a registered type with a raw 256-byte parameter
  // block (must be <= the type's param_size). Returns {} and logs on error.
  auto CreateMaterial(MaterialTypeId type, std::span<const std::byte> params) -> MaterialHandle;
  void DestroyMaterial(MaterialHandle handle, std::uint64_t retire_timeline_value);

  [[nodiscard]]
  auto MaterialTypes() -> MaterialRegistry & {
    return material_types_;
  }

  [[nodiscard]]
  auto MaterialTypes() const -> const MaterialRegistry & {
    return material_types_;
  }

  [[nodiscard]]
  auto PbrMaterialType() const -> MaterialTypeId {
    return pbr_type_;
  }

  // Resolves a texture handle to its bindless image/sampler indices (dummy
  // fallbacks when the handle is invalid) for custom material parameters.
  [[nodiscard]]
  auto ResolveTexture(TextureHandle handle) const -> TextureBinding;

  auto CreateMesh(const MeshDesc &desc) -> MeshHandle;
  void DestroyMesh(MeshHandle handle, std::uint64_t retire_timeline_value);

  // --- Instances ----------------------------------------------------------
  auto AddInstance(const InstanceDesc &desc) -> InstanceHandle;
  void SetTransform(InstanceHandle handle, const glm::mat4 &transform);
  void SetVisible(InstanceHandle handle, bool visible);
  void SetMaterialOverride(InstanceHandle handle, MaterialHandle material);
  void SetCustom(InstanceHandle handle, const glm::vec4 &custom);
  void Remove(InstanceHandle handle, std::uint64_t retire_timeline_value);

  // --- Lights -------------------------------------------------------------
  // Local lights (point/spot) are packed into a per-frame-slot SSBO addressed
  // through FrameData::light_table and clustered per (screen tile, log depth
  // slice) in the per-slot cluster grid buffer at FrameData::cluster_data;
  // directional lights feed the CSM path and PrimaryLight() returns the first
  // active directional light.
  static constexpr std::uint32_t kMaxLocalLights = 256;

  auto AddLight(const LightDesc &desc) -> LightHandle;
  void UpdateLight(LightHandle handle, const LightDesc &desc);
  void RemoveLight(LightHandle handle);
  [[nodiscard]]
  auto PrimaryLight() const -> const LightDesc &;

  [[nodiscard]]
  auto LightCount() const -> std::uint32_t {
    return local_light_count_;
  }

  [[nodiscard]]
  auto LightAddress(std::uint32_t slot) const -> std::uint64_t {
    return slot < kFrameSlots && light_buffers_[slot]
               ? static_cast<std::uint64_t>(light_buffers_[slot].Address())
               : 0U;
  }

  // Packs the active point/spot lights into the given frame slot's buffer and
  // flushes host writes. Call after the slot's previous submission retired.
  auto UploadLights(std::uint32_t slot) -> bool;

  [[nodiscard]]
  auto ClusterAddress(std::uint32_t slot) const -> std::uint64_t {
    return slot < kFrameSlots && cluster_buffers_[slot]
               ? static_cast<std::uint64_t>(cluster_buffers_[slot].Address())
               : 0U;
  }

  [[nodiscard]]
  auto ClusterBuffer(std::uint32_t slot) const -> VkBuffer {
    return slot < kFrameSlots && cluster_buffers_[slot] ? cluster_buffers_[slot].Handle()
                                                        : VK_NULL_HANDLE;
  }

  // Flushes pending texture uploads without waiting; the renderer's frame
  // submission waits on the uploader timeline (TextureUploadValue()) so no
  // CPU stall occurs. Mesh geometry is uploaded incrementally through
  // RecordUploads during a frame.
  auto Commit(std::uint64_t retire_timeline_value) -> bool;

  // Uploader timeline value of the most recent flushed texture batch. Pass to
  // the frame submission as a wait semaphore when non-zero.
  [[nodiscard]]
  auto TextureUploadValue() const -> std::uint64_t {
    return texture_upload_value_;
  }

  // Per-frame mesh upload budget for the shared staging buffer (bytes).
  static constexpr std::size_t kDefaultMeshUploadBudget = 6U * 1024U * 1024U;

  // Records budgeted staging -> arena copies for pending meshes into `cmd`.
  // Must be called after the frame command buffer begins recording and before
  // any pass binds VertexBuffer()/IndexBuffer(). Returns false on allocation
  // or upload failure. `retire_timeline_value` is the current frame's timeline
  // value, used to defer destruction of replaced arena buffers.
  auto RecordUploads(VkCommandBuffer cmd, std::uint32_t slot, std::uint64_t retire_timeline_value,
                     std::size_t budget_bytes = kDefaultMeshUploadBudget) -> bool;

  // True while any live mesh is still waiting for its budgeted GPU upload.
  [[nodiscard]]
  auto HasPendingMeshUploads() const -> bool;

  // Reclaims object-slot reuse batches, freed mesh ranges and empty arena
  // buffers whose timeline value completed. `retire_timeline_value` is the
  // latest submitted frame timeline value used for deferred buffer release.
  void CollectGarbage(std::uint64_t completed_timeline_value,
                      std::uint64_t retire_timeline_value = 0);

  // --- Per-frame GPU buffers ---------------------------------------------
  auto EnsureObjectCapacity(const vkw::Device &device, vkw::Allocator &allocator,
                            DeletionQueue &deletion, std::uint32_t capacity,
                            std::uint64_t retire_timeline_value) -> bool;
  auto WriteInstances(std::uint32_t slot, std::span<const InstanceData> instances) -> bool;
  auto WriteCullItems(std::uint32_t slot, std::span<const CullItem> items) -> bool;

  [[nodiscard]]
  auto ObjectCapacity() const -> std::uint32_t {
    return object_capacity_;
  }

  [[nodiscard]]
  auto ObjectHighWater() const -> std::uint32_t {
    return object_high_water_;
  }

  [[nodiscard]]
  auto InstanceAddress(std::uint32_t slot) const -> std::uint64_t {
    return slot < kFrameSlots
               ? static_cast<std::uint64_t>(object_buffers_.instances[slot].Address())
               : 0U;
  }

  [[nodiscard]]
  auto CullItemAddress(std::uint32_t slot) const -> std::uint64_t {
    return slot < kFrameSlots
               ? static_cast<std::uint64_t>(object_buffers_.cull_items[slot].Address())
               : 0U;
  }

  [[nodiscard]]
  auto VisibilityAddress(std::uint32_t index) const -> std::uint64_t {
    return index < kVisibilityBufferCount
               ? static_cast<std::uint64_t>(object_buffers_.visibility[index].Address())
               : 0U;
  }

  [[nodiscard]]
  auto VisibilityBuffer(std::uint32_t index) const -> const vkw::Buffer & {
    return object_buffers_.visibility[index < kVisibilityBufferCount ? index : 0];
  }

  // --- Accessors used by DrawList / passes --------------------------------
  struct GpuMaterialInfo {
    MaterialTypeId type = kInvalidMaterialTypeId;
    BlendMode blend = BlendMode::kOpaque;
    bool double_sided = false;
    std::uint32_t table_index = 0;
  };

  struct GpuMeshPrimitive {
    std::uint32_t first_index = 0;  // relative to the mesh's index array
    std::uint32_t index_count = 0;
    MaterialHandle material{};
    float bounds_min[3] = {};
    float bounds_max[3] = {};
    bool has_bounds = false;
    bool excluded_from_fit = false;
  };

  struct MeshSlot {
    std::vector<GpuMeshPrimitive> primitives;
    // CPU geometry is held only until the budgeted GPU upload completes.
    std::vector<Vertex> pending_vertices;
    std::vector<std::uint32_t> pending_indices;
    RangeAllocator::Range vertex_alloc{};
    RangeAllocator::Range index_alloc{};
    std::uint32_t vertex_offset = 0;  // in vertices inside the arena buffer
    std::uint32_t index_offset = 0;   // in indices inside the arena buffer
    std::uint32_t uploaded_vertices = 0;
    std::uint32_t uploaded_indices = 0;
    bool uploaded = true;
    float bounds_min[3] = {};
    float bounds_max[3] = {};
    bool has_bounds = false;
  };

  struct InstanceSlot {
    MeshHandle mesh{};
    MaterialHandle material_override{};
    glm::mat4 transform{1.0F};
    glm::vec4 custom{0.0F};
    bool visible = true;
    std::vector<std::uint32_t> object_slots;
  };

  [[nodiscard]]
  auto Ready() const -> bool {
    return static_cast<bool>(vertex_buffer_) && static_cast<bool>(index_buffer_);
  }

  [[nodiscard]]
  auto VertexBuffer() const -> const vkw::Buffer & {
    return vertex_buffer_;
  }

  [[nodiscard]]
  auto IndexBuffer() const -> const vkw::Buffer & {
    return index_buffer_;
  }

  [[nodiscard]]
  auto Materials() -> HandleTable<MaterialTag, GpuMaterialInfo> & {
    return materials_;
  }

  [[nodiscard]]
  auto Materials() const -> const HandleTable<MaterialTag, GpuMaterialInfo> & {
    return materials_;
  }

  [[nodiscard]]
  auto Meshes() const -> const HandleTable<MeshTag, MeshSlot> & {
    return meshes_;
  }

  [[nodiscard]]
  auto Instances() const -> const HandleTable<InstanceTag, InstanceSlot> & {
    return instances_;
  }

  [[nodiscard]]
  auto MaterialTableIndex(MaterialHandle handle) const -> std::uint32_t;

  // World-space bounds of all visible instance geometry (used for shadow
  // cascade fitting and camera framing).
  auto ComputeWorldBounds(glm::vec3 &out_min, glm::vec3 &out_max, bool exclude_from_fit) const
      -> bool;

  [[nodiscard]]
  auto PendingTextureCount() const -> std::size_t {
    return textures_.Slots().size();
  }

 private:
  struct ObjectBuffers {
    std::array<vkw::Buffer, kFrameSlots> instances;
    std::array<vkw::Buffer, kFrameSlots> cull_items;
    std::array<vkw::Buffer, kVisibilityBufferCount> visibility;
  };

  struct PendingSlotFree {
    std::uint64_t timeline_value = 0;
    std::vector<std::uint32_t> slots;
  };

  struct PendingMeshFree {
    std::uint64_t timeline_value = 0;
    RangeAllocator::Range vertex_alloc{};
    RangeAllocator::Range index_alloc{};
  };

  struct PendingTextureStaging {
    std::uint64_t timeline_value = 0;
    std::vector<vkw::Buffer> staging;
  };

  auto UploadTexture(const TextureData &data) -> GpuTexture;
  auto RegisterTexture(BindlessResources &bindless, GpuTexture &texture, const Sampler &sampler)
      -> bool;
  auto AllocateObjectSlot() -> std::uint32_t;
  void ReleaseObjectSlotsNow(std::vector<std::uint32_t> slots);
  auto EnsureUploadStaging(std::uint32_t slot) -> bool;
  auto EnsureArenaBuffers(VkCommandBuffer cmd, std::uint64_t retire_timeline_value,
                          bool &vertex_growth_copied, bool &index_growth_copied) -> bool;
  void FreeMeshRanges(const RangeAllocator::Range &vertex_range,
                      const RangeAllocator::Range &index_range);
  void ReleaseEmptyArena(std::uint64_t retire_timeline_value);

  MaterialRegistry material_types_;
  MaterialTypeId pbr_type_ = kInvalidMaterialTypeId;

  GpuContext *context_ = nullptr;
  std::shared_ptr<SamplerCache> sampler_cache_;
  bool sampler_anisotropy_supported_ = false;
  float max_anisotropy_ = 1.0F;

  HandleTable<TextureTag, GpuTexture> textures_;
  HandleTable<MaterialTag, GpuMaterialInfo> materials_;
  HandleTable<MeshTag, MeshSlot> meshes_;
  HandleTable<InstanceTag, InstanceSlot> instances_;
  HandleTable<LightTag, LightDesc> lights_;

  GpuTexture dummy_srgb_;
  GpuTexture dummy_linear_;
  GpuTexture dummy_black_;
  GpuTexture dummy_normal_;

  vkw::Buffer vertex_buffer_;
  vkw::Buffer index_buffer_;
  RangeAllocator vertex_allocator_{16};
  RangeAllocator index_allocator_{4};
  std::uint64_t vertex_capacity_bytes_ = 0;
  std::uint64_t index_capacity_bytes_ = 0;
  std::deque<MeshHandle> pending_mesh_uploads_;
  std::vector<PendingMeshFree> pending_mesh_frees_;
  std::array<vkw::Buffer, kFrameSlots> upload_staging_;
  std::vector<vkw::Buffer> pending_staging_;
  std::vector<PendingTextureStaging> pending_texture_staging_;
  std::uint64_t texture_upload_value_ = 0;
  bool pending_uploads_ = false;

  ObjectBuffers object_buffers_;
  std::uint32_t object_capacity_ = 0;
  std::uint32_t object_high_water_ = 0;
  std::vector<std::uint32_t> free_object_slots_;
  std::vector<PendingSlotFree> pending_slot_frees_;

  std::array<vkw::Buffer, kFrameSlots> light_buffers_;
  std::array<vkw::Buffer, kFrameSlots> cluster_buffers_;
  std::uint32_t local_light_count_ = 0;
  bool warned_light_overflow_ = false;
};

}  // namespace vkr
