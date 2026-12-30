#include "render/RenderWorld.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>

#include "core/Grow.hpp"
#include "core/Log.hpp"
#include "core/MathUtil.hpp"
#include "gpu/GpuContext.hpp"
#include "render/LightClusters.hpp"
#include "vkw/Commands.hpp"
#include "vkw/DebugUtils.hpp"

namespace vkr {

namespace {

constexpr std::uint64_t kMinArenaBytes = 1024U * 1024U;

auto GrowArenaCapacity(std::uint64_t required) -> std::uint64_t {
  std::uint64_t capacity = kMinArenaBytes;
  while (capacity < required) {
    capacity *= 2U;
  }
  return capacity;
}

}  // namespace

// Shared sampler objects and bindless sampler slots, keyed by sampler
// parameters. Textures hold a reference; the last release retires the slot.
struct SamplerCache {
  struct Key {
    VkFilter mag_filter = VK_FILTER_LINEAR;
    VkFilter min_filter = VK_FILTER_LINEAR;
    VkSamplerMipmapMode mipmap_mode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    VkSamplerAddressMode wrap_s = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VkSamplerAddressMode wrap_t = VK_SAMPLER_ADDRESS_MODE_REPEAT;

    auto operator==(const Key &) const -> bool = default;
  };

  struct KeyHash {
    auto operator()(const Key &key) const noexcept -> std::size_t {
      std::size_t hash = 0xcbf29ce484222325ULL;
      const auto mix = [&hash](std::uint64_t value) {
        hash ^= value;
        hash *= 0x100000001b3ULL;
      };
      mix(static_cast<std::uint64_t>(key.mag_filter));
      mix(static_cast<std::uint64_t>(key.min_filter));
      mix(static_cast<std::uint64_t>(key.mipmap_mode));
      mix(static_cast<std::uint64_t>(key.wrap_s));
      mix(static_cast<std::uint64_t>(key.wrap_t));
      return hash;
    }
  };

  struct Entry {
    Key key{};
    vkw::Sampler sampler;
    BindlessResources::SamplerHandle handle{};
    std::uint32_t ref_count = 0;
  };

  std::unordered_map<Key, std::uint32_t, KeyHash> by_key;
  std::unordered_map<std::uint32_t, Entry> entries;

  auto Acquire(vkw::Allocator &allocator, BindlessResources &bindless, const Sampler &desc,
               bool anisotropy_supported, float max_anisotropy)
      -> BindlessResources::SamplerHandle {
    const Key key{
        .mag_filter = desc.mag_filter,
        .min_filter = desc.min_filter,
        .mipmap_mode = desc.mipmap_mode,
        .wrap_s = desc.wrap_s,
        .wrap_t = desc.wrap_t,
    };
    if (const auto existing = by_key.find(key); existing != by_key.end()) {
      const auto entry_it = entries.find(existing->second);
      if (entry_it != entries.end()) {
        ++entry_it->second.ref_count;
        return entry_it->second.handle;
      }
    }
    const bool linear = desc.mag_filter == VK_FILTER_LINEAR || desc.min_filter == VK_FILTER_LINEAR;
    const bool use_anisotropy = anisotropy_supported && linear && max_anisotropy > 1.0F;
    const VkSamplerCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = desc.mag_filter,
        .minFilter = desc.min_filter,
        .mipmapMode = desc.mipmap_mode,
        .addressModeU = desc.wrap_s,
        .addressModeV = desc.wrap_t,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .mipLodBias = 0.0F,
        .anisotropyEnable = use_anisotropy ? VK_TRUE : VK_FALSE,
        .maxAnisotropy = use_anisotropy ? max_anisotropy : 1.0F,
        .compareEnable = VK_FALSE,
        .compareOp = VK_COMPARE_OP_ALWAYS,
        .minLod = 0.0F,
        .maxLod = VK_LOD_CLAMP_NONE,
        .borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK,
        .unnormalizedCoordinates = VK_FALSE,
    };
    vkw::Sampler sampler = allocator.CreateSampler(info);
    if (!sampler) {
      vkr::log::Error("failed to create sampler");
      return {};
    }
    const BindlessResources::SamplerHandle handle = bindless.RegisterSampler(sampler.Handle());
    if (!handle) {
      vkr::log::Error("bindless sampler registry full");
      return {};
    }
    const std::uint32_t index = handle.index;
    Entry entry;
    entry.key = key;
    entry.sampler = std::move(sampler);
    entry.handle = handle;
    entry.ref_count = 1;
    entries.emplace(index, std::move(entry));
    by_key.emplace(key, index);
    return handle;
  }

  void Release(BindlessResources &bindless, std::uint32_t index) {
    const auto it = entries.find(index);
    if (it == entries.end()) {
      return;
    }
    if (--it->second.ref_count > 0) {
      return;
    }
    const Key key = it->second.key;
    static_cast<void>(bindless.UnregisterSampler(it->second.handle));
    it->second.sampler.Reset();
    by_key.erase(key);
    entries.erase(it);
  }

  void Clear(BindlessResources &bindless) {
    for (auto &[index, entry] : entries) {
      static_cast<void>(index);
      static_cast<void>(bindless.UnregisterSampler(entry.handle));
      entry.sampler.Reset();
    }
    entries.clear();
    by_key.clear();
  }
};

auto PackLightData(const LightDesc &desc, GpuLightData &out) -> bool {
  if (desc.type == LightType::kDirectional) {
    return false;
  }
  const float intensity = std::max(desc.intensity, 0.0F);
  if (!(intensity > 0.0F) || !(desc.range > 0.0F)) {
    return false;
  }
  out = GpuLightData{};
  out.position_range[0] = desc.position.x;
  out.position_range[1] = desc.position.y;
  out.position_range[2] = desc.position.z;
  out.position_range[3] = desc.range;
  glm::vec3 direction = desc.direction;
  const float length = glm::length(direction);
  direction = length > 1e-6F ? direction / length : glm::vec3(0.0F, 0.0F, -1.0F);
  out.direction_outer[0] = direction.x;
  out.direction_outer[1] = direction.y;
  out.direction_outer[2] = direction.z;
  out.color_inner[0] = std::max(desc.color.x, 0.0F) * intensity;
  out.color_inner[1] = std::max(desc.color.y, 0.0F) * intensity;
  out.color_inner[2] = std::max(desc.color.z, 0.0F) * intensity;
  if (desc.type == LightType::kSpot) {
    const float outer = std::clamp(desc.outer_cone_deg, 0.5F, 179.0F);
    const float inner = std::clamp(desc.inner_cone_deg, 0.0F, outer);
    out.direction_outer[3] = std::cos(outer * kPi / 180.0F);
    out.color_inner[3] = std::cos(inner * kPi / 180.0F);
    out.type_params[0] = 1;
  } else {
    out.direction_outer[3] = -2.0F;
    out.color_inner[3] = -2.0F;
    out.type_params[0] = 0;
  }
  return true;
}

auto LoadMipZero(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
                 const vkw::Image &image, VkExtent2D extent, std::span<const std::byte> data)
    -> bool {
  const bool host_copy = allocator.CanUploadHostCopy(image);
  if (host_copy) {
    return vkw::UploadImageDataHostCopy(device, allocator, image, extent, data,
                                        VK_IMAGE_LAYOUT_GENERAL)
           == VK_SUCCESS;
  }
  return uploader.UploadImageData(allocator, image, extent, data, VK_IMAGE_LAYOUT_GENERAL)
         == VK_SUCCESS;
}

RenderWorld::~RenderWorld() { Shutdown(); }

auto RenderWorld::RegisterTexture(BindlessResources &bindless, GpuTexture &texture,
                                  const Sampler &sampler) -> bool {
  if (!texture.valid) {
    return true;
  }
  if (!sampler_cache_) {
    sampler_cache_ = std::make_shared<SamplerCache>();
  }
  texture.bindless_image = bindless.RegisterSampled(texture.view.Handle());
  texture.bindless_sampler = sampler_cache_->Acquire(
      context_->Allocator(), bindless, sampler, sampler_anisotropy_supported_, max_anisotropy_);
  if (!texture.bindless_image || !texture.bindless_sampler) {
    if (texture.bindless_image) {
      static_cast<void>(bindless.UnregisterSampled(texture.bindless_image));
      texture.bindless_image = {};
    }
    if (texture.bindless_sampler) {
      sampler_cache_->Release(bindless, texture.bindless_sampler.index);
      texture.bindless_sampler = {};
    }
    return false;
  }
  return true;
}

auto RenderWorld::UploadTexture(const TextureData &data) -> GpuTexture {
  const vkw::Device &device = context_->Device();
  vkw::Allocator &allocator = context_->Allocator();
  vkw::Uploader &uploader = context_->Uploader();
  GpuTexture out;
  const std::uint32_t mip_levels = data.MipLevels();
  const bool generate_mips =
      mip_levels == 1 && !data.compressed
      && (data.format == VK_FORMAT_R8G8B8A8_SRGB || data.format == VK_FORMAT_R8G8B8A8_UNORM);
  const std::uint32_t total_mips =
      generate_mips ? vkw::MipLevelCount(data.width, data.height) : mip_levels;

  out.image = allocator.CreateImage(
      vkw::MakeImageCreateInfo2D(data.format, {data.width, data.height},
                                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                                     | (generate_mips ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0U),
                                 total_mips));
  if (!out.image) {
    vkr::log::Error("failed to create texture image ({}x{})", data.width, data.height);
    return out;
  }
  out.view = allocator.CreateImageView(vkw::MakeImageViewCreateInfo2D(
      out.image.Handle(), data.format, VK_IMAGE_ASPECT_COLOR_BIT, total_mips));
  if (!out.view) {
    vkr::log::Error("failed to create texture view");
    return out;
  }

  if (mip_levels == 1 && !generate_mips) {
    if (!LoadMipZero(device, allocator, uploader, out.image, {data.width, data.height},
                     data.levels[0])) {
      vkr::log::Error("failed to upload texture");
      return out;
    }
  } else if (generate_mips) {
    if (!LoadMipZero(device, allocator, uploader, out.image, {data.width, data.height},
                     data.levels[0])) {
      vkr::log::Error("failed to upload texture");
      return out;
    }
    if (vkw::GenerateMipmaps(device, uploader, out.image) != VK_SUCCESS) {
      vkr::log::Error("mip generation failed; texture stays single-level");
    }
  } else {
    std::vector<VkDeviceSize> offsets;
    offsets.reserve(data.levels.size());
    VkDeviceSize total_size = 0;
    for (const auto &level : data.levels) {
      offsets.push_back(total_size);
      total_size += static_cast<VkDeviceSize>(level.size());
    }
    vkw::Buffer staging =
        allocator.CreateBuffer(vkw::HostBufferDesc(total_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT));
    if (!staging) {
      vkr::log::Error("failed to create KTX2 staging buffer");
      return out;
    }
    for (std::size_t level = 0; level < data.levels.size(); ++level) {
      if (!staging.Write(data.levels[level], static_cast<std::size_t>(offsets[level]))) {
        vkr::log::Error("failed to stage KTX2 texture data");
        return out;
      }
    }
    const VkImage image_handle = out.image.Handle();
    const std::uint32_t width = data.width;
    const std::uint32_t height = data.height;
    uploader.Record([&device, staging_handle = staging.Handle(), image_handle, offsets, width,
                     height](VkCommandBuffer cmd) {
      vkw::CmdImageBarrier(device, cmd, image_handle, VK_IMAGE_ASPECT_COLOR_BIT,
                           VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           vkw::stage::kTopOfPipe, vkw::access::kNone, vkw::stage::kTransfer,
                           vkw::access::kTransferWrite);
      for (std::uint32_t level = 0; level < static_cast<std::uint32_t>(offsets.size()); ++level) {
        const VkBufferImageCopy region{
            .bufferOffset = offsets[level],
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
            .imageOffset = {0, 0, 0},
            .imageExtent = {std::max(1U, width >> level), std::max(1U, height >> level), 1},
        };
        vkw::CmdCopyBufferToImage(device, cmd, staging_handle, image_handle,
                                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, region);
      }
      vkw::CmdImageBarrier(device, cmd, image_handle, VK_IMAGE_ASPECT_COLOR_BIT,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                           vkw::stage::kTransfer, vkw::access::kTransferWrite,
                           vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
    });
    pending_staging_.push_back(std::move(staging));
  }
  out.valid = true;
  pending_uploads_ = true;
  return out;
}

auto RenderWorld::Init(GpuContext &context) -> bool {
  Shutdown();
  context_ = &context;
  material_types_.Clear();
  pbr_type_ = RegisterBuiltinMaterialTypes(material_types_);
  if (pbr_type_ == kInvalidMaterialTypeId) {
    vkr::log::Error("failed to register built-in PBR material type");
    Shutdown();
    return false;
  }
  const VkPhysicalDeviceFeatures features = context.Device().Features();
  const float limit = std::min(16.0F, context.Device().Properties().limits.maxSamplerAnisotropy);
  sampler_anisotropy_supported_ = features.samplerAnisotropy == VK_TRUE && limit > 1.0F;
  max_anisotropy_ = limit > 0.0F ? limit : 1.0F;
  sampler_cache_ = std::make_shared<SamplerCache>();
  auto make_dummy = [this](VkFormat format, std::array<std::byte, 4> texel) {
    TextureData data;
    data.format = format;
    data.width = 1;
    data.height = 1;
    data.srgb = format == VK_FORMAT_R8G8B8A8_SRGB;
    data.owned_pixels.assign(texel.begin(), texel.end());
    data.levels.push_back(std::span<const std::byte>(data.owned_pixels));
    return UploadTexture(data);
  };
  dummy_srgb_ = make_dummy(VK_FORMAT_R8G8B8A8_SRGB,
                           {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}});
  dummy_linear_ = make_dummy(VK_FORMAT_R8G8B8A8_UNORM,
                             {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}});
  dummy_black_ = make_dummy(VK_FORMAT_R8G8B8A8_UNORM,
                            {std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}});
  dummy_normal_ = make_dummy(VK_FORMAT_R8G8B8A8_UNORM,
                             {std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}});
  BindlessResources &bindless = context.Bindless();
  for (GpuTexture *dummy : {&dummy_srgb_, &dummy_linear_, &dummy_black_, &dummy_normal_}) {
    if (!RegisterTexture(bindless, *dummy, Sampler{})) {
      vkr::log::Error("bindless registry full while registering dummy textures");
      Shutdown();
      return false;
    }
  }
  const auto light_flags =
      VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT;
  for (vkw::Buffer &buffer : light_buffers_) {
    buffer = context.Allocator().CreateBuffer(vkw::HostBufferDesc(
        static_cast<VkDeviceSize>(kMaxLocalLights) * sizeof(GpuLightData), light_flags));
    if (!buffer || buffer.Address() == 0) {
      vkr::log::Error("failed to create local light buffer");
      Shutdown();
      return false;
    }
  }
  for (vkw::Buffer &buffer : cluster_buffers_) {
    buffer = context.Allocator().CreateBuffer(vkw::BufferDesc{
        .size = static_cast<VkDeviceSize>(kLightClusterBufferBytes),
        .usage = light_flags,
    });
    if (!buffer || buffer.Address() == 0) {
      vkr::log::Error("failed to create light cluster buffer");
      Shutdown();
      return false;
    }
  }
  local_light_count_ = 0;
  warned_light_overflow_ = false;
  return Commit(0);
}

auto RenderWorld::CreateTexture(const TextureData &data, const Sampler &sampler) -> TextureHandle {
  if (context_ == nullptr) {
    return {};
  }
  GpuTexture gpu = UploadTexture(data);
  if (!gpu.valid) {
    return {};
  }
  if (!RegisterTexture(context_->Bindless(), gpu, sampler)) {
    vkr::log::Error("bindless registry full while registering texture");
    return {};
  }
  return textures_.Create(std::move(gpu));
}

void RenderWorld::DestroyTexture(TextureHandle handle, std::uint64_t retire_timeline_value) {
  if (context_ == nullptr) {
    return;
  }
  auto texture = std::make_shared<GpuTexture>();
  if (!textures_.Take(handle, *texture)) {
    return;
  }
  BindlessResources *bindless = &context_->Bindless();
  std::shared_ptr<SamplerCache> cache = sampler_cache_;
  context_->Deletion().Defer(
      retire_timeline_value, [texture, bindless, cache = std::move(cache)]() {
        if (texture->bindless_image) {
          static_cast<void>(bindless->UnregisterSampled(texture->bindless_image));
          texture->bindless_image = {};
        }
        if (texture->bindless_sampler) {
          if (cache) {
            cache->Release(*bindless, texture->bindless_sampler.index);
          }
          texture->bindless_sampler = {};
        }
        *texture = GpuTexture{};
      });
}

auto RenderWorld::MaterialTableIndex(MaterialHandle handle) const -> std::uint32_t {
  const GpuMaterialInfo *info = materials_.Get(handle);
  return info != nullptr ? info->table_index : 0U;
}

auto RenderWorld::ResolveTexture(TextureHandle handle) const -> TextureBinding {
  const GpuTexture *slot = textures_.Get(handle);
  const bool valid = slot != nullptr && slot->valid;
  const GpuTexture *chosen = valid ? slot : &dummy_srgb_;
  return TextureBinding{
      .image_index = chosen->BindlessImageIndex(),
      .sampler_index = chosen->BindlessSamplerIndex(),
      .valid = valid,
  };
}

auto RenderWorld::CreateMaterial(const MaterialDesc &desc) -> MaterialHandle {
  if (context_ == nullptr) {
    return {};
  }
  auto texture_indices = [this](TextureHandle handle,
                                const GpuTexture &dummy) -> std::array<std::uint32_t, 2> {
    const GpuTexture *slot = textures_.Get(handle);
    const GpuTexture *chosen = (slot != nullptr && slot->valid) ? slot : &dummy;
    return {chosen->BindlessImageIndex(), chosen->BindlessSamplerIndex()};
  };
  auto has_texture = [this](TextureHandle handle) -> bool {
    const GpuTexture *slot = textures_.Get(handle);
    return slot != nullptr && slot->valid;
  };

  MaterialData entry{};
  std::memcpy(entry.base_color, desc.base_color, sizeof(entry.base_color));
  std::memcpy(entry.emissive, desc.emissive, sizeof(entry.emissive));
  entry.params0[0] = desc.metallic;
  entry.params0[1] = desc.roughness;
  entry.params0[2] = desc.alpha_cutoff;
  entry.params0[3] = desc.normal_scale;
  entry.params1[0] = desc.dielectric_f0[0];
  entry.params1[1] = desc.dielectric_f0[1];
  entry.params1[2] = desc.dielectric_f0[2];
  entry.params1[3] = desc.clearcoat;
  entry.params2[0] = desc.clearcoat_roughness;
  entry.params2[1] = desc.unlit ? 1.0F : 0.0F;
  entry.params2[2] = desc.alpha_mode == AlphaMode::kOpaque
                         ? 0.0F
                         : (desc.alpha_mode == AlphaMode::kMask ? 1.0F : 2.0F);
  entry.params2[3] = desc.occlusion_strength;
  const std::array<std::array<std::uint32_t, 2>, 4> slots = {
      texture_indices(desc.base_texture, dummy_srgb_),
      texture_indices(desc.metalrough_texture, dummy_linear_),
      texture_indices(desc.normal_texture, dummy_normal_),
      texture_indices(desc.emissive_texture, dummy_black_),
  };
  for (std::size_t slot = 0; slot < 4; ++slot) {
    entry.texture_indices[slot] = slots[slot][0];
    entry.sampler_indices[slot] = slots[slot][1];
  }
  entry.tex_flags[0] = has_texture(desc.base_texture) ? 1U : 0U;
  entry.tex_flags[1] = has_texture(desc.metalrough_texture) ? 1U : 0U;
  entry.tex_flags[2] = has_texture(desc.normal_texture) ? 1U : 0U;
  entry.tex_flags[3] = has_texture(desc.emissive_texture) ? 1U : 0U;
  const auto occlusion = texture_indices(desc.occlusion_texture, dummy_linear_);
  entry.texture_indices2[0] = occlusion[0];
  entry.sampler_indices2[0] = occlusion[1];
  entry.tex_flags2[0] = has_texture(desc.occlusion_texture) ? 1U : 0U;

  const std::byte *bytes = reinterpret_cast<const std::byte *>(&entry);
  MaterialHandle handle =
      CreateMaterial(pbr_type_, std::span<const std::byte>(bytes, sizeof(entry)));
  if (!handle) {
    return {};
  }
  GpuMaterialInfo *info = materials_.Get(handle);
  if (info != nullptr) {
    info->blend =
        desc.alpha_mode == AlphaMode::kOpaque
            ? BlendMode::kOpaque
            : (desc.alpha_mode == AlphaMode::kMask ? BlendMode::kMasked : BlendMode::kBlend);
    info->double_sided = desc.double_sided;
  }
  return handle;
}

auto RenderWorld::CreateMaterial(MaterialTypeId type, std::span<const std::byte> params)
    -> MaterialHandle {
  if (context_ == nullptr) {
    return {};
  }
  const MaterialTypeInfo *type_info = material_types_.Get(type);
  if (type_info == nullptr) {
    vkr::log::Error("CreateMaterial: unknown material type id {}", type);
    return {};
  }
  if (params.size() > type_info->param_size || type_info->param_size > kMaterialSlotBytes) {
    vkr::log::Error("CreateMaterial: parameter block size {} exceeds type '{}' param_size {}",
                    params.size(), type_info->id_string, type_info->param_size);
    return {};
  }
  const std::uint32_t base = context_->Materials().Allocate(1);
  if (base == UINT32_MAX) {
    vkr::log::Error("global material table is full");
    return {};
  }
  if (!context_->Materials().Write(base, params)) {
    context_->Materials().Release(base, 1);
    vkr::log::Error("failed to write global material table");
    return {};
  }
  GpuMaterialInfo info{
      .type = type,
      .blend = type_info->blend,
      .double_sided = type_info->double_sided,
      .table_index = base,
  };
  MaterialHandle handle = materials_.Create(info);
  if (!handle) {
    context_->Materials().Release(base, 1);
  }
  return handle;
}

void RenderWorld::DestroyMaterial(MaterialHandle handle, std::uint64_t retire_timeline_value) {
  if (context_ == nullptr) {
    return;
  }
  GpuMaterialInfo info;
  if (!materials_.Take(handle, info)) {
    return;
  }
  MaterialTable *table = &context_->Materials();
  const std::uint32_t base = info.table_index;
  context_->Deletion().Defer(retire_timeline_value, [table, base]() { table->Release(base, 1); });
}

auto RenderWorld::CreateMesh(const MeshDesc &desc) -> MeshHandle {
  MeshSlot slot;
  slot.primitives.reserve(desc.primitives.size());
  glm::vec3 bounds_min(std::numeric_limits<float>::max());
  glm::vec3 bounds_max(std::numeric_limits<float>::lowest());
  bool has_bounds = false;
  for (const MeshPrimitiveDesc &primitive : desc.primitives) {
    GpuMeshPrimitive out;
    out.first_index = primitive.first_index;
    out.index_count = primitive.index_count;
    out.material = primitive.material;
    std::memcpy(out.bounds_min, primitive.bounds_min, sizeof(out.bounds_min));
    std::memcpy(out.bounds_max, primitive.bounds_max, sizeof(out.bounds_max));
    out.has_bounds = primitive.has_bounds;
    out.excluded_from_fit = primitive.excluded_from_fit;
    if (out.has_bounds) {
      has_bounds = true;
      bounds_min =
          glm::min(bounds_min, glm::vec3(out.bounds_min[0], out.bounds_min[1], out.bounds_min[2]));
      bounds_max =
          glm::max(bounds_max, glm::vec3(out.bounds_max[0], out.bounds_max[1], out.bounds_max[2]));
    }
    slot.primitives.push_back(out);
  }
  if (!has_bounds && !desc.vertices.empty()) {
    for (const Vertex &vertex : desc.vertices) {
      bounds_min = glm::min(bounds_min,
                            glm::vec3(vertex.position[0], vertex.position[1], vertex.position[2]));
      bounds_max = glm::max(bounds_max,
                            glm::vec3(vertex.position[0], vertex.position[1], vertex.position[2]));
    }
    has_bounds = true;
  }
  if (has_bounds) {
    slot.bounds_min[0] = bounds_min.x;
    slot.bounds_min[1] = bounds_min.y;
    slot.bounds_min[2] = bounds_min.z;
    slot.bounds_max[0] = bounds_max.x;
    slot.bounds_max[1] = bounds_max.y;
    slot.bounds_max[2] = bounds_max.z;
    slot.has_bounds = true;
  }

  const bool has_geometry = !desc.vertices.empty() || !desc.indices.empty();
  if (!desc.vertices.empty()) {
    slot.vertex_alloc = vertex_allocator_.Allocate(static_cast<std::uint64_t>(desc.vertices.size())
                                                   * sizeof(Vertex));
    slot.vertex_offset = static_cast<std::uint32_t>(slot.vertex_alloc.offset / sizeof(Vertex));
    slot.pending_vertices.assign(desc.vertices.begin(), desc.vertices.end());
  }
  if (!desc.indices.empty()) {
    slot.index_alloc = index_allocator_.Allocate(static_cast<std::uint64_t>(desc.indices.size())
                                                 * sizeof(std::uint32_t));
    slot.index_offset = static_cast<std::uint32_t>(slot.index_alloc.offset / sizeof(std::uint32_t));
    slot.pending_indices.assign(desc.indices.begin(), desc.indices.end());
  }
  // Without a GPU context (CPU-only tests) meshes are considered local and
  // ready immediately; no upload staging is needed.
  slot.uploaded = context_ == nullptr || !has_geometry;
  if (slot.uploaded) {
    std::vector<Vertex>().swap(slot.pending_vertices);
    std::vector<std::uint32_t>().swap(slot.pending_indices);
  }
  const MeshHandle handle = meshes_.Create(std::move(slot));
  if (!meshes_.Get(handle)->uploaded) {
    pending_mesh_uploads_.push_back(handle);
  }
  return handle;
}

void RenderWorld::DestroyMesh(MeshHandle handle, std::uint64_t retire_timeline_value) {
  MeshSlot slot;
  if (!meshes_.Take(handle, slot)) {
    return;
  }
  if (context_ == nullptr || retire_timeline_value == 0) {
    FreeMeshRanges(slot.vertex_alloc, slot.index_alloc);
    ReleaseEmptyArena(retire_timeline_value);
    return;
  }
  pending_mesh_frees_.push_back(PendingMeshFree{
      .timeline_value = retire_timeline_value,
      .vertex_alloc = slot.vertex_alloc,
      .index_alloc = slot.index_alloc,
  });
}

void RenderWorld::FreeMeshRanges(const RangeAllocator::Range &vertex_range,
                                 const RangeAllocator::Range &index_range) {
  if (vertex_range.Valid()) {
    vertex_allocator_.Free(vertex_range);
  }
  if (index_range.Valid()) {
    index_allocator_.Free(index_range);
  }
}

void RenderWorld::ReleaseEmptyArena(std::uint64_t retire_timeline_value) {
  if (!vertex_allocator_.Empty() || !index_allocator_.Empty()) {
    return;
  }
  if (context_ != nullptr && (vertex_buffer_ || index_buffer_)) {
    if (retire_timeline_value == 0) {
      vertex_buffer_.Reset();
      index_buffer_.Reset();
    } else {
      auto retired = std::make_shared<std::pair<vkw::Buffer, vkw::Buffer>>(
          std::make_pair(std::move(vertex_buffer_), std::move(index_buffer_)));
      vertex_buffer_.Reset();
      index_buffer_.Reset();
      context_->Deletion().Defer(retire_timeline_value, [retired]() {});
    }
  }
  vertex_capacity_bytes_ = 0;
  index_capacity_bytes_ = 0;
  vertex_allocator_.Reset();
  index_allocator_.Reset();
}

auto RenderWorld::EnsureUploadStaging(std::uint32_t slot) -> bool {
  if (slot >= kFrameSlots) {
    return false;
  }
  if (upload_staging_[slot]) {
    return true;
  }
  if (context_ == nullptr) {
    return false;
  }
  upload_staging_[slot] = context_->Allocator().CreateBuffer(vkw::HostBufferDesc(
      static_cast<VkDeviceSize>(kDefaultMeshUploadBudget), VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT));
  if (!upload_staging_[slot] || upload_staging_[slot].Mapped() == nullptr) {
    vkr::log::Error("failed to create mesh upload staging buffer");
    upload_staging_[slot].Reset();
    return false;
  }
  return true;
}

auto RenderWorld::EnsureArenaBuffers(VkCommandBuffer cmd, std::uint64_t retire_timeline_value,
                                     bool &vertex_growth_copied, bool &index_growth_copied)
    -> bool {
  vertex_growth_copied = false;
  index_growth_copied = false;
  if (context_ == nullptr) {
    return true;
  }
  vkw::Device &device = context_->Device();
  vkw::Allocator &allocator = context_->Allocator();
  const auto grow = [&](vkw::Buffer &buffer, std::uint64_t &capacity, std::uint64_t required,
                        VkBufferUsageFlags2 usage, const char *name, bool &copied) -> bool {
    copied = false;
    if (required == 0 || (buffer && required <= capacity)) {
      return true;
    }
    const std::uint64_t new_capacity = GrowArenaCapacity(required);
    vkw::Buffer fresh = allocator.CreateBuffer(vkw::BufferDesc{
        .size = new_capacity,
        .usage = usage,
        .memory_usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
    });
    if (!fresh) {
      vkr::log::Error("failed to allocate mesh arena buffer '{}' ({} bytes)", name, new_capacity);
      return false;
    }
    vkw::SetObjectName(device, fresh.Handle(), name);
    if (buffer) {
      vkw::CmdBufferBarrier(device, cmd, buffer.Handle(), vkw::stage::kVertexInput,
                            vkw::access::kVertexAttributeRead | vkw::access::kIndexRead,
                            vkw::stage::kTransfer, vkw::access::kTransferRead);
      vkw::CmdCopyBuffer(device, cmd, buffer.Handle(), fresh.Handle(), buffer.Size());
      vkw::CmdBufferBarrier(device, cmd, fresh.Handle(), vkw::stage::kTransfer,
                            vkw::access::kTransferWrite, vkw::stage::kTransfer,
                            vkw::access::kTransferWrite);
      copied = true;
      auto retired = std::make_shared<vkw::Buffer>(std::move(buffer));
      if (retire_timeline_value == 0) {
        retired->Reset();
      } else {
        context_->Deletion().Defer(retire_timeline_value, [retired]() {});
      }
    }
    buffer = std::move(fresh);
    capacity = new_capacity;
    return true;
  };
  if (!grow(vertex_buffer_, vertex_capacity_bytes_, vertex_allocator_.HighWater(),
            VK_BUFFER_USAGE_2_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_2_TRANSFER_DST_BIT
                | VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT,
            "world.vertices", vertex_growth_copied)) {
    return false;
  }
  return grow(index_buffer_, index_capacity_bytes_, index_allocator_.HighWater(),
              VK_BUFFER_USAGE_2_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_2_TRANSFER_DST_BIT
                  | VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT,
              "world.indices", index_growth_copied);
}

auto RenderWorld::HasPendingMeshUploads() const -> bool {
  for (const MeshHandle handle : pending_mesh_uploads_) {
    const MeshSlot *mesh = meshes_.Get(handle);
    if (mesh != nullptr && !mesh->uploaded) {
      return true;
    }
  }
  return false;
}

auto RenderWorld::RecordUploads(VkCommandBuffer cmd, std::uint32_t slot,
                                std::uint64_t retire_timeline_value, std::size_t budget_bytes)
    -> bool {
  if (context_ == nullptr) {
    return true;
  }
  if (slot >= kFrameSlots) {
    return false;
  }
  while (!pending_mesh_uploads_.empty()) {
    const MeshSlot *pending = meshes_.Get(pending_mesh_uploads_.front());
    if (pending == nullptr || pending->uploaded) {
      pending_mesh_uploads_.pop_front();
    } else {
      break;
    }
  }
  if (pending_mesh_uploads_.empty() || budget_bytes == 0) {
    return true;
  }
  if (!EnsureUploadStaging(slot)) {
    return false;
  }
  const bool vertex_had_buffer = static_cast<bool>(vertex_buffer_);
  const bool index_had_buffer = static_cast<bool>(index_buffer_);
  bool vertex_growth_copied = false;
  bool index_growth_copied = false;
  if (!EnsureArenaBuffers(cmd, retire_timeline_value, vertex_growth_copied, index_growth_copied)) {
    return false;
  }
  vkw::Device &device = context_->Device();
  vkw::Buffer &staging = upload_staging_[slot];
  const std::size_t budget_cap =
      std::min({budget_bytes, kDefaultMeshUploadBudget, static_cast<std::size_t>(staging.Size())});
  if (budget_cap == 0) {
    return true;
  }
  auto *mapped = static_cast<std::byte *>(staging.Mapped());
  if (mapped == nullptr) {
    return false;
  }

  // Order this frame's transfer writes after the previous frame's vertex/index
  // reads. A buffer grown via GPU copy already received a transfer barrier.
  if (vertex_had_buffer && !vertex_growth_copied) {
    vkw::CmdBufferBarrier(device, cmd, vertex_buffer_.Handle(), vkw::stage::kVertexInput,
                          vkw::access::kVertexAttributeRead, vkw::stage::kTransfer,
                          vkw::access::kTransferWrite);
  }
  if (index_had_buffer && !index_growth_copied) {
    vkw::CmdBufferBarrier(device, cmd, index_buffer_.Handle(), vkw::stage::kVertexInput,
                          vkw::access::kIndexRead, vkw::stage::kTransfer,
                          vkw::access::kTransferWrite);
  }

  std::size_t budget_remaining = budget_cap;
  std::size_t staging_offset = 0;
  bool vertex_transfer_written = vertex_growth_copied;
  bool index_transfer_written = index_growth_copied;
  while (!pending_mesh_uploads_.empty() && budget_remaining > 0) {
    const MeshHandle handle = pending_mesh_uploads_.front();
    MeshSlot *mesh = meshes_.Get(handle);
    if (mesh == nullptr || mesh->uploaded) {
      pending_mesh_uploads_.pop_front();
      continue;
    }
    bool made_progress = false;
    const std::size_t vertex_total = mesh->pending_vertices.size();
    if (mesh->uploaded_vertices < vertex_total) {
      const std::size_t remaining = vertex_total - mesh->uploaded_vertices;
      const std::size_t count = std::min(budget_remaining / sizeof(Vertex), remaining);
      if (count > 0) {
        const std::size_t bytes = count * sizeof(Vertex);
        std::memcpy(mapped + staging_offset,
                    mesh->pending_vertices.data() + mesh->uploaded_vertices, bytes);
        const VkDeviceSize dst_offset =
            mesh->vertex_alloc.offset
            + static_cast<VkDeviceSize>(mesh->uploaded_vertices) * sizeof(Vertex);
        vkw::CmdCopyBuffer(device, cmd, staging.Handle(), vertex_buffer_.Handle(),
                           static_cast<VkDeviceSize>(bytes),
                           static_cast<VkDeviceSize>(staging_offset), dst_offset);
        staging_offset += bytes;
        budget_remaining -= bytes;
        mesh->uploaded_vertices += static_cast<std::uint32_t>(count);
        vertex_transfer_written = true;
        made_progress = true;
      }
    }
    const std::size_t index_total = mesh->pending_indices.size();
    if (mesh->uploaded_indices < index_total) {
      const std::size_t remaining = index_total - mesh->uploaded_indices;
      const std::size_t count = std::min(budget_remaining / sizeof(std::uint32_t), remaining);
      if (count > 0) {
        const std::size_t bytes = count * sizeof(std::uint32_t);
        std::memcpy(mapped + staging_offset, mesh->pending_indices.data() + mesh->uploaded_indices,
                    bytes);
        const VkDeviceSize dst_offset =
            mesh->index_alloc.offset
            + static_cast<VkDeviceSize>(mesh->uploaded_indices) * sizeof(std::uint32_t);
        vkw::CmdCopyBuffer(device, cmd, staging.Handle(), index_buffer_.Handle(),
                           static_cast<VkDeviceSize>(bytes),
                           static_cast<VkDeviceSize>(staging_offset), dst_offset);
        staging_offset += bytes;
        budget_remaining -= bytes;
        mesh->uploaded_indices += static_cast<std::uint32_t>(count);
        index_transfer_written = true;
        made_progress = true;
      }
    }
    if (mesh->uploaded_vertices == vertex_total && mesh->uploaded_indices == index_total) {
      std::vector<Vertex>().swap(mesh->pending_vertices);
      std::vector<std::uint32_t>().swap(mesh->pending_indices);
      mesh->uploaded = true;
      pending_mesh_uploads_.pop_front();
      continue;
    }
    if (!made_progress || budget_remaining < sizeof(std::uint32_t)) {
      break;
    }
  }
  if (staging_offset > 0 && !staging.Flush(0, static_cast<VkDeviceSize>(staging_offset))) {
    vkr::log::Error("failed to flush mesh upload staging buffer");
    return false;
  }
  if (vertex_transfer_written) {
    vkw::CmdBufferBarrier(device, cmd, vertex_buffer_.Handle(), vkw::stage::kTransfer,
                          vkw::access::kTransferWrite, vkw::stage::kVertexInput,
                          vkw::access::kVertexAttributeRead);
  }
  if (index_transfer_written) {
    vkw::CmdBufferBarrier(device, cmd, index_buffer_.Handle(), vkw::stage::kTransfer,
                          vkw::access::kTransferWrite, vkw::stage::kVertexInput,
                          vkw::access::kIndexRead);
  }
  return true;
}

auto RenderWorld::AllocateObjectSlot() -> std::uint32_t {
  if (!free_object_slots_.empty()) {
    const std::uint32_t slot = free_object_slots_.back();
    free_object_slots_.pop_back();
    return slot;
  }
  return object_high_water_++;
}

auto RenderWorld::AddInstance(const InstanceDesc &desc) -> InstanceHandle {
  const MeshSlot *mesh = meshes_.Get(desc.mesh);
  if (mesh == nullptr) {
    return {};
  }
  InstanceSlot slot;
  slot.mesh = desc.mesh;
  slot.material_override = desc.material_override;
  slot.transform = desc.transform;
  slot.custom = desc.custom;
  slot.visible = desc.visible;
  slot.object_slots.reserve(mesh->primitives.size());
  for (std::size_t i = 0; i < mesh->primitives.size(); ++i) {
    slot.object_slots.push_back(AllocateObjectSlot());
  }
  return instances_.Create(std::move(slot));
}

void RenderWorld::SetTransform(InstanceHandle handle, const glm::mat4 &transform) {
  if (InstanceSlot *slot = instances_.Get(handle)) {
    slot->transform = transform;
  }
}

void RenderWorld::SetVisible(InstanceHandle handle, bool visible) {
  if (InstanceSlot *slot = instances_.Get(handle)) {
    slot->visible = visible;
  }
}

void RenderWorld::SetMaterialOverride(InstanceHandle handle, MaterialHandle material) {
  if (InstanceSlot *slot = instances_.Get(handle)) {
    slot->material_override = material;
  }
}

void RenderWorld::SetCustom(InstanceHandle handle, const glm::vec4 &custom) {
  if (InstanceSlot *slot = instances_.Get(handle)) {
    slot->custom = custom;
  }
}

void RenderWorld::ReleaseObjectSlotsNow(std::vector<std::uint32_t> slots) {
  if (slots.empty()) {
    return;
  }
  const std::uint32_t zero = 0;
  for (const std::uint32_t slot : slots) {
    if (slot < object_capacity_) {
      for (std::uint32_t index = 0; index < kVisibilityBufferCount; ++index) {
        vkw::Buffer &buffer = object_buffers_.visibility[index];
        if (buffer) {
          static_cast<void>(buffer.Write(std::span<const std::uint32_t>(&zero, 1),
                                         static_cast<std::size_t>(slot) * sizeof(std::uint32_t)));
        }
      }
    }
    free_object_slots_.push_back(slot);
  }
}

void RenderWorld::Remove(InstanceHandle handle, std::uint64_t retire_timeline_value) {
  InstanceSlot slot;
  if (!instances_.Take(handle, slot)) {
    return;
  }
  if (slot.object_slots.empty()) {
    return;
  }
  if (retire_timeline_value == 0) {
    ReleaseObjectSlotsNow(std::move(slot.object_slots));
    return;
  }
  pending_slot_frees_.push_back(PendingSlotFree{.timeline_value = retire_timeline_value,
                                                .slots = std::move(slot.object_slots)});
}

void RenderWorld::CollectGarbage(std::uint64_t completed_timeline_value,
                                 std::uint64_t retire_timeline_value) {
  for (std::size_t i = 0; i < pending_slot_frees_.size();) {
    if (pending_slot_frees_[i].timeline_value <= completed_timeline_value) {
      std::vector<std::uint32_t> slots = std::move(pending_slot_frees_[i].slots);
      pending_slot_frees_.erase(pending_slot_frees_.begin() + static_cast<std::ptrdiff_t>(i));
      ReleaseObjectSlotsNow(std::move(slots));
    } else {
      ++i;
    }
  }
  for (std::size_t i = 0; i < pending_mesh_frees_.size();) {
    if (pending_mesh_frees_[i].timeline_value <= completed_timeline_value) {
      const PendingMeshFree pending = pending_mesh_frees_[i];
      pending_mesh_frees_.erase(pending_mesh_frees_.begin() + static_cast<std::ptrdiff_t>(i));
      FreeMeshRanges(pending.vertex_alloc, pending.index_alloc);
    } else {
      ++i;
    }
  }
  ReleaseEmptyArena(retire_timeline_value);
  if (context_ != nullptr) {
    vkw::Uploader &uploader = context_->Uploader();
    if (uploader.Timeline() != VK_NULL_HANDLE) {
      const std::uint64_t upload_completed = uploader.CompletedValue();
      for (std::size_t i = 0; i < pending_texture_staging_.size();) {
        if (pending_texture_staging_[i].timeline_value <= upload_completed) {
          pending_texture_staging_.erase(pending_texture_staging_.begin()
                                         + static_cast<std::ptrdiff_t>(i));
        } else {
          ++i;
        }
      }
      if (upload_completed > 0) {
        static_cast<void>(uploader.Wait(upload_completed));
      }
    }
  }
}

auto RenderWorld::AddLight(const LightDesc &desc) -> LightHandle { return lights_.Create(desc); }

void RenderWorld::UpdateLight(LightHandle handle, const LightDesc &desc) {
  if (LightDesc *slot = lights_.Get(handle)) {
    *slot = desc;
  }
}

void RenderWorld::RemoveLight(LightHandle handle) { lights_.Destroy(handle); }

auto RenderWorld::PrimaryLight() const -> const LightDesc & {
  for (const auto &slot : lights_.Slots()) {
    if (slot.alive && slot.value.type == LightType::kDirectional) {
      return slot.value;
    }
  }
  static const LightDesc kDefaultLight{};
  return kDefaultLight;
}

auto RenderWorld::UploadLights(std::uint32_t slot) -> bool {
  if (slot >= kFrameSlots || !light_buffers_[slot]) {
    return false;
  }
  std::array<GpuLightData, kMaxLocalLights> packed{};
  std::uint32_t count = 0;
  bool truncated = false;
  for (const auto &entry : lights_.Slots()) {
    if (!entry.alive || entry.value.type == LightType::kDirectional) {
      continue;
    }
    if (count >= kMaxLocalLights) {
      truncated = true;
      break;
    }
    GpuLightData data{};
    if (PackLightData(entry.value, data)) {
      packed[count++] = data;
    }
  }
  if (truncated && !warned_light_overflow_) {
    vkr::log::Warning("local light count exceeds {}; extra lights are ignored", kMaxLocalLights);
    warned_light_overflow_ = true;
  }
  local_light_count_ = count;
  if (count == 0) {
    return true;
  }
  return light_buffers_[slot].Write(std::span<const GpuLightData>(packed.data(), count));
}

auto RenderWorld::Commit(std::uint64_t /*retire_timeline_value*/) -> bool {
  if (context_ == nullptr) {
    return false;
  }
  if (!pending_uploads_) {
    return true;
  }
  vkw::Uploader &uploader = context_->Uploader();
  std::uint64_t value = 0;
  if (uploader.Flush(value) != VK_SUCCESS) {
    vkr::log::Error("failed to flush RenderWorld uploads");
    return false;
  }
  if (!pending_staging_.empty()) {
    pending_texture_staging_.push_back(PendingTextureStaging{
        .timeline_value = value,
        .staging = std::move(pending_staging_),
    });
    pending_staging_.clear();
  }
  texture_upload_value_ = value;
  pending_uploads_ = false;
  return true;
}

auto RenderWorld::EnsureObjectCapacity(const vkw::Device &device, vkw::Allocator &allocator,
                                       DeletionQueue &deletion, std::uint32_t capacity,
                                       std::uint64_t retire_timeline_value) -> bool {
  capacity = std::max(capacity, 1U);
  if (capacity <= object_capacity_) {
    return true;
  }
  const std::uint32_t new_capacity = GrowCapacity(capacity);
  ObjectBuffers fresh;
  const auto storage_flags =
      VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT;
  for (std::uint32_t slot = 0; slot < kFrameSlots; ++slot) {
    fresh.instances[slot] = allocator.CreateBuffer(vkw::HostBufferDesc(
        static_cast<VkDeviceSize>(new_capacity) * sizeof(InstanceData), storage_flags));
    if (!fresh.instances[slot] || fresh.instances[slot].Address() == 0) {
      vkr::log::Error("failed to create instance data buffer");
      return false;
    }
    fresh.cull_items[slot] = allocator.CreateBuffer(vkw::HostBufferDesc(
        static_cast<VkDeviceSize>(new_capacity) * sizeof(CullItem), storage_flags));
    if (!fresh.cull_items[slot] || fresh.cull_items[slot].Address() == 0) {
      vkr::log::Error("failed to create cull item buffer");
      return false;
    }
  }
  const std::vector<std::uint32_t> zeros(new_capacity, 0U);
  for (std::uint32_t index = 0; index < kVisibilityBufferCount; ++index) {
    fresh.visibility[index] = allocator.CreateBuffer(vkw::HostBufferDesc(
        static_cast<VkDeviceSize>(new_capacity) * sizeof(std::uint32_t), storage_flags));
    if (!fresh.visibility[index] || fresh.visibility[index].Address() == 0) {
      vkr::log::Error("failed to create object visibility buffer");
      return false;
    }
    if (!fresh.visibility[index].Write(std::span<const std::uint32_t>(zeros))) {
      vkr::log::Error("failed to initialize object visibility buffer");
      return false;
    }
  }
  (void)device;
  auto retired = std::make_shared<ObjectBuffers>(std::move(object_buffers_));
  object_buffers_ = std::move(fresh);
  object_capacity_ = new_capacity;
  bool has_retired = false;
  for (const vkw::Buffer &buffer : retired->instances) {
    has_retired = has_retired || static_cast<bool>(buffer);
  }
  for (const vkw::Buffer &buffer : retired->cull_items) {
    has_retired = has_retired || static_cast<bool>(buffer);
  }
  for (const vkw::Buffer &buffer : retired->visibility) {
    has_retired = has_retired || static_cast<bool>(buffer);
  }
  if (has_retired) {
    deletion.Defer(retire_timeline_value, [retired]() {});
  }
  return true;
}

auto RenderWorld::WriteInstances(std::uint32_t slot, std::span<const InstanceData> instances)
    -> bool {
  if (slot >= kFrameSlots || !object_buffers_.instances[slot]
      || instances.size() > object_capacity_) {
    return false;
  }
  if (instances.empty()) {
    return true;
  }
  return object_buffers_.instances[slot].Write(std::as_bytes(instances));
}

auto RenderWorld::WriteCullItems(std::uint32_t slot, std::span<const CullItem> items) -> bool {
  if (slot >= kFrameSlots || !object_buffers_.cull_items[slot] || items.size() > object_capacity_) {
    return false;
  }
  if (items.empty()) {
    return true;
  }
  return object_buffers_.cull_items[slot].Write(std::as_bytes(items));
}

auto RenderWorld::ComputeWorldBounds(glm::vec3 &out_min, glm::vec3 &out_max,
                                     bool exclude_from_fit) const -> bool {
  out_min = glm::vec3(std::numeric_limits<float>::max());
  out_max = glm::vec3(std::numeric_limits<float>::lowest());
  bool found = false;
  for (const auto &instance_entry : instances_.Slots()) {
    if (!instance_entry.alive || !instance_entry.value.visible) {
      continue;
    }
    const InstanceSlot &instance = instance_entry.value;
    const MeshSlot *mesh = meshes_.Get(instance.mesh);
    if (mesh == nullptr || !mesh->uploaded) {
      continue;
    }
    for (const GpuMeshPrimitive &primitive : mesh->primitives) {
      if (!primitive.has_bounds || (exclude_from_fit && primitive.excluded_from_fit)) {
        continue;
      }
      for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 local(
            (corner & 1) != 0 ? primitive.bounds_max[0] : primitive.bounds_min[0],
            (corner & 2) != 0 ? primitive.bounds_max[1] : primitive.bounds_min[1],
            (corner & 4) != 0 ? primitive.bounds_max[2] : primitive.bounds_min[2]);
        const glm::vec3 world_point = glm::vec3(instance.transform * glm::vec4(local, 1.0F));
        out_min = glm::min(out_min, world_point);
        out_max = glm::max(out_max, world_point);
        found = true;
      }
    }
  }
  return found;
}

void RenderWorld::Shutdown() {
  if (context_ != nullptr) {
    BindlessResources &bindless = context_->Bindless();
    auto unregister = [&bindless, this](GpuTexture &texture) {
      if (texture.bindless_image) {
        static_cast<void>(bindless.UnregisterSampled(texture.bindless_image));
        texture.bindless_image = {};
      }
      if (texture.bindless_sampler) {
        if (sampler_cache_) {
          sampler_cache_->Release(bindless, texture.bindless_sampler.index);
        }
        texture.bindless_sampler = {};
      }
      texture = GpuTexture{};
    };
    for (auto &slot : textures_.Slots()) {
      if (slot.alive) {
        unregister(slot.value);
      }
    }
    for (GpuTexture *dummy : {&dummy_srgb_, &dummy_linear_, &dummy_black_, &dummy_normal_}) {
      unregister(*dummy);
    }
    if (sampler_cache_) {
      sampler_cache_->Clear(bindless);
      sampler_cache_.reset();
    }
    for (auto &slot : materials_.Slots()) {
      if (slot.alive) {
        context_->Materials().Release(slot.value.table_index, 1);
      }
    }
  } else {
    sampler_cache_.reset();
  }
  sampler_anisotropy_supported_ = false;
  max_anisotropy_ = 1.0F;
  material_types_.Clear();
  pbr_type_ = kInvalidMaterialTypeId;
  textures_.Clear();
  materials_.Clear();
  meshes_.Clear();
  instances_.Clear();
  lights_.Clear();
  pending_staging_.clear();
  pending_texture_staging_.clear();
  texture_upload_value_ = 0;
  pending_mesh_uploads_.clear();
  pending_mesh_frees_.clear();
  for (vkw::Buffer &buffer : upload_staging_) {
    buffer.Reset();
  }
  vertex_buffer_.Reset();
  index_buffer_.Reset();
  vertex_allocator_.Reset();
  index_allocator_.Reset();
  vertex_capacity_bytes_ = 0;
  index_capacity_bytes_ = 0;
  for (vkw::Buffer &buffer : object_buffers_.instances) {
    buffer.Reset();
  }
  for (vkw::Buffer &buffer : object_buffers_.cull_items) {
    buffer.Reset();
  }
  for (vkw::Buffer &buffer : object_buffers_.visibility) {
    buffer.Reset();
  }
  object_capacity_ = 0;
  object_high_water_ = 0;
  free_object_slots_.clear();
  pending_slot_frees_.clear();
  for (vkw::Buffer &buffer : light_buffers_) {
    buffer.Reset();
  }
  for (vkw::Buffer &buffer : cluster_buffers_) {
    buffer.Reset();
  }
  local_light_count_ = 0;
  warned_light_overflow_ = false;
  pending_uploads_ = false;
  context_ = nullptr;
}

}  // namespace vkr
