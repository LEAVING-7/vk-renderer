#include "world/RenderSync.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

#include "core/Log.hpp"
#include "core/MathUtil.hpp"

namespace vkr {
namespace {

auto MakeMaterialDesc(const Material &source, const std::vector<TextureHandle> &textures)
    -> MaterialDesc {
  MaterialDesc desc;
  std::copy_n(source.base_color, 4, desc.base_color);
  std::copy_n(source.emissive, 3, desc.emissive);
  desc.metallic = source.metallic;
  desc.roughness = source.roughness;
  desc.alpha_cutoff = source.alpha_cutoff;
  desc.normal_scale = source.normal_scale;
  std::copy_n(source.dielectric_f0, 3, desc.dielectric_f0);
  desc.clearcoat = source.clearcoat;
  desc.clearcoat_roughness = source.clearcoat_roughness;
  desc.occlusion_strength = source.occlusion_strength;
  desc.alpha_mode = source.alpha_mode;
  desc.double_sided = source.double_sided;
  desc.unlit = source.unlit;
  const auto resolve = [&textures](std::int32_t index) -> TextureHandle {
    if (index < 0 || static_cast<std::size_t>(index) >= textures.size()) {
      return {};
    }
    const TextureHandle handle = textures[static_cast<std::size_t>(index)];
    return handle;
  };
  desc.base_texture = resolve(source.base_texture);
  desc.metalrough_texture = resolve(source.metalrough_texture);
  desc.normal_texture = resolve(source.normal_texture);
  desc.emissive_texture = resolve(source.emissive_texture);
  desc.occlusion_texture = resolve(source.occlusion_texture);
  return desc;
}

auto LightDirectionFromAngles(const DirectionalLight &light) -> glm::vec3 {
  const float az = light.azimuth_deg * kPi / 180.0F;
  const float el = light.elevation_deg * kPi / 180.0F;
  return glm::vec3(std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az));
}

auto LightWorldMatrix(const entt::registry &registry, entt::entity entity) -> glm::mat4 {
  if (const WorldTransform *world = registry.try_get<WorldTransform>(entity); world != nullptr) {
    return world->current;
  }
  if (const LocalTransform *local = registry.try_get<LocalTransform>(entity); local != nullptr) {
    return local->Matrix();
  }
  return glm::mat4(1.0F);
}

auto LightForwardFromMatrix(const glm::mat4 &matrix) -> glm::vec3 {
  glm::vec3 forward(-matrix[2]);
  const float length = glm::length(forward);
  return length > 1e-6F ? forward / length : glm::vec3(0.0F, 0.0F, -1.0F);
}

}  // namespace

auto RenderSync::EnsureModelResources(AssetRegistry &assets, RenderWorld &render_world,
                                      AssetId model) -> RenderSync::ModelGpu * {
  if (const auto it = models_.find(model.value); it != models_.end()) {
    return &it->second;
  }
  const ModelData *data = assets.Model(model);
  if (data == nullptr) {
    return nullptr;
  }
  ModelGpu gpu;
  gpu.textures.resize(data->textures.size());
  for (std::size_t i = 0; i < data->textures.size(); ++i) {
    const TextureData *decoded =
        i < data->decoded_textures.size() ? data->decoded_textures[i].get() : nullptr;
    if (decoded != nullptr) {
      gpu.textures[i] = render_world.CreateTexture(*decoded, data->textures[i].sampler);
    }
  }
  assets.ReleaseDecodedTextures(model);
  gpu.materials.resize(data->materials.size());
  gpu.material_created.assign(data->materials.size(), false);
  for (std::size_t i = 0; i < data->materials.size(); ++i) {
    gpu.materials[i] =
        render_world.CreateMaterial(MakeMaterialDesc(data->materials[i], gpu.textures));
    gpu.material_created[i] = static_cast<bool>(gpu.materials[i]);
  }
  gpu.meshes.resize(data->meshes.size());
  const auto [it, inserted] = models_.emplace(model.value, std::move(gpu));
  static_cast<void>(inserted);
  return &it->second;
}

auto RenderSync::EnsureMesh(AssetRegistry &assets, RenderWorld &render_world, AssetId model,
                            ModelGpu &gpu, std::uint32_t mesh_index) -> MeshHandle {
  if (mesh_index >= gpu.meshes.size()) {
    return {};
  }
  if (gpu.meshes[mesh_index]) {
    return gpu.meshes[mesh_index];
  }
  const ModelData *data = assets.Model(model);
  if (data == nullptr || mesh_index >= data->meshes.size()) {
    return {};
  }
  const Mesh &mesh = data->meshes[mesh_index];
  std::vector<MeshPrimitiveDesc> primitives;
  primitives.reserve(mesh.primitives.size());
  for (const MeshPrimitive &source : mesh.primitives) {
    MeshPrimitiveDesc desc;
    desc.first_index = source.first_index;
    desc.index_count = source.index_count;
    if (source.material < gpu.materials.size()) {
      desc.material = gpu.materials[source.material];
    }
    std::copy_n(source.bounds_min, 3, desc.bounds_min);
    std::copy_n(source.bounds_max, 3, desc.bounds_max);
    desc.has_bounds = source.has_bounds;
    desc.excluded_from_fit = source.excluded_from_fit;
    primitives.push_back(desc);
  }
  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;
  if (!assets.TakeMeshGeometry(model, mesh_index, vertices, indices)) {
    return {};
  }
  const MeshDesc desc{
      .vertices = std::span<const Vertex>(vertices),
      .indices = std::span<const std::uint32_t>(indices),
      .primitives = std::span<const MeshPrimitiveDesc>(primitives),
  };
  gpu.meshes[mesh_index] = render_world.CreateMesh(desc);
  return gpu.meshes[mesh_index];
}

auto RenderSync::EnsureMaterial(AssetRegistry &assets, RenderWorld &render_world,
                                AssetId material_id) -> MaterialHandle {
  if (!material_id.Valid()) {
    return {};
  }
  const ModelData *data = nullptr;
  std::uint32_t material_index = 0;
  if (!assets.ResolveMaterial(material_id, data, material_index)) {
    return {};
  }
  const AssetId model = assets.ModelIdFor(material_id);
  ModelGpu *gpu = EnsureModelResources(assets, render_world, model);
  if (gpu == nullptr || material_index >= gpu->materials.size()) {
    return {};
  }
  return gpu->materials[material_index];
}

void RenderSync::Run(World &world, AssetRegistry &assets, RenderWorld &render_world,
                     std::uint64_t retire_timeline_value) {
  entt::registry &registry = world.Registry();

  for (const entt::entity entity : registry.view<MeshRenderer, WorldTransform>()) {
    const MeshRenderer &renderer = registry.get<MeshRenderer>(entity);
    const ModelData *model_data = nullptr;
    std::uint32_t mesh_index = 0;
    if (!assets.ResolveMesh(renderer.mesh, model_data, mesh_index)) {
      if (const auto existing = proxies_.find(entity); existing != proxies_.end()) {
        render_world.Remove(existing->second.instance, retire_timeline_value);
        proxies_.erase(existing);
        if (registry.valid(entity)) {
          registry.remove<RenderProxy>(entity);
        }
      }
      continue;
    }
    const AssetId model_id = assets.ModelIdFor(renderer.mesh);
    ModelGpu *gpu = EnsureModelResources(assets, render_world, model_id);
    if (gpu == nullptr) {
      continue;
    }
    const MeshHandle mesh_handle = EnsureMesh(assets, render_world, model_id, *gpu, mesh_index);
    if (!mesh_handle) {
      continue;
    }
    const MaterialHandle override_handle =
        renderer.material.Valid() ? EnsureMaterial(assets, render_world, renderer.material)
                                  : MaterialHandle{};
    const bool changed = [&]() {
      const auto it = proxies_.find(entity);
      return it == proxies_.end() || it->second.mesh != renderer.mesh
             || it->second.material_override != renderer.material
             || it->second.model != model_id;
    }();
    if (changed) {
      if (const auto existing = proxies_.find(entity); existing != proxies_.end()) {
        render_world.Remove(existing->second.instance, retire_timeline_value);
        proxies_.erase(existing);
      }
      const glm::mat4 world_matrix = registry.get<WorldTransform>(entity).current;
      const InstanceDesc desc{
          .mesh = mesh_handle,
          .material_override = override_handle,
          .transform = world_matrix,
          .visible = world.EffectiveVisible(entity),
      };
      const InstanceHandle instance = render_world.AddInstance(desc);
      if (!instance) {
        vkr::log::Error("failed to create render instance for entity");
        continue;
      }
      proxies_[entity] = ProxyRecord{
          .instance = instance,
          .model = model_id,
          .mesh = renderer.mesh,
          .material_override = renderer.material,
      };
      registry.emplace_or_replace<RenderProxy>(entity, RenderProxy{.instance = instance});
    } else {
      ProxyRecord &record = proxies_.at(entity);
      render_world.SetTransform(record.instance, registry.get<WorldTransform>(entity).current);
      render_world.SetVisible(record.instance, world.EffectiveVisible(entity));
      render_world.SetMaterialOverride(record.instance, override_handle);
      registry.emplace_or_replace<RenderProxy>(entity, RenderProxy{.instance = record.instance});
    }
  }

  for (auto it = proxies_.begin(); it != proxies_.end();) {
    const entt::entity entity = it->first;
    if (!registry.valid(entity) || !registry.all_of<MeshRenderer, WorldTransform>(entity)) {
      render_world.Remove(it->second.instance, retire_timeline_value);
      if (registry.valid(entity)) {
        registry.remove<RenderProxy>(entity);
      }
      it = proxies_.erase(it);
    } else {
      ++it;
    }
  }

  // All light components -> RenderWorld. Directional lights feed the CSM path,
  // point/spot lights go into the per-frame local light table.
  const auto sync_light = [&](entt::entity entity, const LightDesc &desc, bool active) {
    if (!active) {
      if (const auto it = lights_.find(entity); it != lights_.end()) {
        render_world.RemoveLight(it->second);
        lights_.erase(it);
      }
      return;
    }
    if (const auto it = lights_.find(entity); it != lights_.end()) {
      render_world.UpdateLight(it->second, desc);
    } else {
      const LightHandle handle = render_world.AddLight(desc);
      if (handle) {
        lights_[entity] = handle;
      }
    }
  };

  for (const entt::entity entity : registry.view<DirectionalLight>()) {
    const DirectionalLight &light = registry.get<DirectionalLight>(entity);
    const LightDesc desc{
        .type = LightType::kDirectional,
        .direction = LightDirectionFromAngles(light),
        .color = glm::vec3(1.0F),
        .intensity = light.intensity,
    };
    sync_light(entity, desc, light.active);
  }
  for (const entt::entity entity : registry.view<PointLight>()) {
    const PointLight &light = registry.get<PointLight>(entity);
    const glm::mat4 world_matrix = LightWorldMatrix(registry, entity);
    const LightDesc desc{
        .type = LightType::kPoint,
        .direction = glm::vec3(0.0F, 0.0F, -1.0F),
        .color = glm::vec3(light.color[0], light.color[1], light.color[2]),
        .intensity = light.intensity,
        .position = glm::vec3(world_matrix[3]),
        .range = light.range,
    };
    sync_light(entity, desc, light.active);
  }
  for (const entt::entity entity : registry.view<SpotLight>()) {
    const SpotLight &light = registry.get<SpotLight>(entity);
    const glm::mat4 world_matrix = LightWorldMatrix(registry, entity);
    const LightDesc desc{
        .type = LightType::kSpot,
        .direction = LightForwardFromMatrix(world_matrix),
        .color = glm::vec3(light.color[0], light.color[1], light.color[2]),
        .intensity = light.intensity,
        .position = glm::vec3(world_matrix[3]),
        .range = light.range,
        .inner_cone_deg = light.inner_angle_deg,
        .outer_cone_deg = light.outer_angle_deg,
    };
    sync_light(entity, desc, light.active);
  }
  for (auto it = lights_.begin(); it != lights_.end();) {
    const entt::entity entity = it->first;
    bool alive = false;
    if (registry.valid(entity)) {
      const DirectionalLight *directional = registry.try_get<DirectionalLight>(entity);
      const PointLight *point = registry.try_get<PointLight>(entity);
      const SpotLight *spot = registry.try_get<SpotLight>(entity);
      alive = (directional != nullptr && directional->active)
              || (point != nullptr && point->active) || (spot != nullptr && spot->active);
    }
    if (!alive) {
      render_world.RemoveLight(it->second);
      it = lights_.erase(it);
    } else {
      ++it;
    }
  }

  // Release GPU resources of unloaded model assets once no proxy uses them.
  std::vector<std::uint64_t> unreleased_models;
  for (const auto &[key, gpu] : models_) {
    const AssetId id{.value = key};
    if (assets.Model(id) != nullptr) {
      continue;
    }
    bool in_use = false;
    for (const auto &[entity, proxy] : proxies_) {
      static_cast<void>(entity);
      if (proxy.model == id) {
        in_use = true;
        break;
      }
    }
    if (!in_use) {
      unreleased_models.push_back(key);
    }
  }
  for (const std::uint64_t key : unreleased_models) {
    const auto it = models_.find(key);
    if (it == models_.end()) {
      continue;
    }
    ModelGpu &gpu = it->second;
    for (const TextureHandle texture : gpu.textures) {
      if (texture) {
        render_world.DestroyTexture(texture, retire_timeline_value);
      }
    }
    for (const MaterialHandle material : gpu.materials) {
      if (material) {
        render_world.DestroyMaterial(material, retire_timeline_value);
      }
    }
    for (const MeshHandle mesh : gpu.meshes) {
      if (mesh) {
        render_world.DestroyMesh(mesh, retire_timeline_value);
      }
    }
    models_.erase(it);
  }
}

void RenderSync::CollectOutlines(const World &world, entt::entity selected,
                                 std::vector<InstanceHandle> &out) const {
  out.clear();
  const entt::registry &registry = world.Registry();
  if (!registry.valid(selected)) {
    return;
  }
  std::vector<entt::entity> stack;
  stack.push_back(selected);
  while (!stack.empty()) {
    const entt::entity entity = stack.back();
    stack.pop_back();
    if (!registry.valid(entity)) {
      continue;
    }
    if (const RenderProxy *proxy = registry.try_get<RenderProxy>(entity);
        proxy != nullptr && proxy->instance) {
      if (std::find(out.begin(), out.end(), proxy->instance) == out.end()) {
        out.push_back(proxy->instance);
      }
    }
    if (const Children *children = registry.try_get<Children>(entity); children != nullptr) {
      for (const entt::entity child : children->value) {
        stack.push_back(child);
      }
    }
  }
}

void RenderSync::Shutdown(RenderWorld &render_world) {
  for (const auto &[entity, proxy] : proxies_) {
    static_cast<void>(entity);
    if (proxy.instance) {
      render_world.Remove(proxy.instance, 0);
    }
  }
  proxies_.clear();
  for (const auto &[entity, handle] : lights_) {
    static_cast<void>(entity);
    render_world.RemoveLight(handle);
  }
  lights_.clear();
  for (auto &[key, gpu] : models_) {
    static_cast<void>(key);
    for (const TextureHandle texture : gpu.textures) {
      if (texture) {
        render_world.DestroyTexture(texture, 0);
      }
    }
    for (const MaterialHandle material : gpu.materials) {
      if (material) {
        render_world.DestroyMaterial(material, 0);
      }
    }
    for (const MeshHandle mesh : gpu.meshes) {
      if (mesh) {
        render_world.DestroyMesh(mesh, 0);
      }
    }
  }
  models_.clear();
}

}  // namespace vkr
