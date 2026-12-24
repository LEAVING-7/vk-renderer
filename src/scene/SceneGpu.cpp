#include "scene/SceneGpu.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <span>

#include "core/GpuCommon.hpp"
#include "core/Log.hpp"
#include "render/ShaderLayout.hpp"
#include "vkw/Commands.hpp"
#include "vkw/DebugUtils.hpp"

namespace vkr {

auto LoadMipZero(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
                 const vkw::Image &image, VkExtent2D extent, std::span<const std::byte> data)
    -> bool {
  const bool host_copy = device.HostImageCopySupported() && allocator.HostImageCopyEnabled()
                         && (image.Usage() & VK_IMAGE_USAGE_HOST_TRANSFER_BIT) != 0
                         && allocator.SupportsHostImageCopyLayout(VK_IMAGE_LAYOUT_GENERAL)
                         && device->vkTransitionImageLayout != nullptr
                         && device->vkCopyMemoryToImage != nullptr;
  if (host_copy) {
    return vkw::UploadImageDataHostCopy(device, allocator, image, extent, data,
                                        VK_IMAGE_LAYOUT_GENERAL)
           == VK_SUCCESS;
  }
  return uploader.UploadImageData(allocator, image, extent, data, VK_IMAGE_LAYOUT_GENERAL)
         == VK_SUCCESS;
}

auto SceneGpu::UploadTexture(const vkw::Device &device, vkw::Allocator &allocator,
                             vkw::Uploader &uploader, const TextureData &data,
                             const GltfSampler &sampler) -> GpuTexture {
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
  const VkSamplerCreateInfo sampler_info{
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = sampler.mag_filter,
      .minFilter = sampler.min_filter,
      .mipmapMode = sampler.mipmap_mode,
      .addressModeU = sampler.wrap_s,
      .addressModeV = sampler.wrap_t,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
      .mipLodBias = 0.0F,
      .anisotropyEnable = VK_FALSE,
      .maxAnisotropy = 1.0F,
      .compareEnable = VK_FALSE,
      .compareOp = VK_COMPARE_OP_ALWAYS,
      .minLod = 0.0F,
      .maxLod = static_cast<float>(total_mips),
      .borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK,
      .unnormalizedCoordinates = VK_FALSE,
  };
  out.sampler = allocator.CreateSampler(sampler_info);
  if (!out.view || !out.sampler) {
    vkr::log::Error("failed to create texture view/sampler");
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
    // Stored mip levels (KTX2): write each level directly into its offset in
    // one staging buffer (no concatenated payload copy), then copy each level
    // with the uploader's pending batch. The staging buffer is retained in
    // pending_staging_ until the batch is waited on.
    std::vector<VkDeviceSize> offsets;
    offsets.reserve(data.levels.size());
    VkDeviceSize total_size = 0;
    for (const auto &level : data.levels) {
      offsets.push_back(total_size);
      total_size += static_cast<VkDeviceSize>(level.size());
    }
    vkw::Buffer staging =
        allocator.CreateBuffer(HostBufferDesc(total_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT));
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
      for (std::uint32_t level = 0; level < offsets.size(); ++level) {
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
  return out;
}

auto SceneGpu::RegisterTexture(BindlessResources &bindless, GpuTexture &texture) -> bool {
  if (!texture.valid) {
    return true;
  }
  texture.bindless_image = bindless.RegisterSampled(texture.view.Handle());
  texture.bindless_sampler = bindless.RegisterSampler(texture.sampler.Handle());
  return static_cast<bool>(texture.bindless_image) && static_cast<bool>(texture.bindless_sampler);
}

auto SceneGpu::Upload(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
                      BindlessResources &bindless, const vkw::DescriptorSetLayout &material_layout,
                      const GltfScene &scene) -> bool {
  // Batch 1: merged vertex/index buffers.
  std::uint64_t value = 0;
  vertex_buffer_ = uploader.UploadBuffer(
      allocator, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      std::as_bytes(std::span(scene.vertices)));
  index_buffer_ = uploader.UploadBuffer(
      allocator, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      std::as_bytes(std::span(scene.indices)));
  if (!vertex_buffer_ || !index_buffer_) {
    vkr::log::Error("failed to upload scene vertex/index buffers");
    return false;
  }
  if (uploader.Flush(value) != VK_SUCCESS || uploader.Wait(value) != VK_SUCCESS) {
    return false;
  }
  vkw::SetObjectName(device, vertex_buffer_.Handle(), "scene.vertices");
  vkw::SetObjectName(device, index_buffer_.Handle(), "scene.indices");

  // Solid-color dummy textures for material slots without a texture.
  auto make_dummy = [this, &device, &allocator, &uploader](VkFormat format,
                                                           std::array<std::byte, 4> texel) {
    TextureData data;
    data.format = format;
    data.width = 1;
    data.height = 1;
    data.srgb = format == VK_FORMAT_R8G8B8A8_SRGB;
    data.owned_pixels.assign(texel.begin(), texel.end());
    data.levels.push_back(std::span<const std::byte>(data.owned_pixels));
    return UploadTexture(device, allocator, uploader, data, GltfSampler{});
  };
  dummy_srgb_ = make_dummy(VK_FORMAT_R8G8B8A8_SRGB,
                           {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}});
  dummy_linear_ = make_dummy(VK_FORMAT_R8G8B8A8_UNORM,
                             {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}});
  dummy_black_ = make_dummy(VK_FORMAT_R8G8B8A8_UNORM,
                            {std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}});
  dummy_normal_ = make_dummy(VK_FORMAT_R8G8B8A8_UNORM,
                             {std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}});
  for (GpuTexture *dummy : {&dummy_srgb_, &dummy_linear_, &dummy_black_, &dummy_normal_}) {
    if (!RegisterTexture(bindless, *dummy)) {
      vkr::log::Error("bindless registry full while registering dummy textures");
      return false;
    }
  }

  // Which color interpretation each texture needs (sRGB wins on conflicts).
  std::vector<bool> texture_needs_srgb(scene.textures.size(), false);
  for (const GltfMaterial &material : scene.materials) {
    if (material.base_texture >= 0) {
      texture_needs_srgb[static_cast<std::size_t>(material.base_texture)] = true;
    }
    if (material.emissive_texture >= 0) {
      texture_needs_srgb[static_cast<std::size_t>(material.emissive_texture)] = true;
    }
  }

  textures_.clear();
  for (std::size_t i = 0; i < scene.textures.size(); ++i) {
    GpuTexture gpu;
    const std::int32_t image_index = scene.textures[i].image;
    if (image_index >= 0) {
      const GltfImage &image = scene.images[static_cast<std::size_t>(image_index)];
      if (!image.encoded.empty()) {
        if (auto data = LoadTextureData(image.encoded, texture_needs_srgb[i], image.name)) {
          gpu = UploadTexture(device, allocator, uploader, *data, scene.textures[i].sampler);
        }
      }
    }
    if (!RegisterTexture(bindless, gpu)) {
      vkr::log::Error("bindless registry full while registering scene textures");
      return false;
    }
    textures_.push_back(std::move(gpu));
  }
  if (uploader.Flush(value) != VK_SUCCESS || uploader.Wait(value) != VK_SUCCESS) {
    return false;
  }
  pending_staging_.clear();

  auto has_texture = [this](std::int32_t index) -> bool {
    return index >= 0 && static_cast<std::size_t>(index) < textures_.size()
           && textures_[static_cast<std::size_t>(index)].valid;
  };
  // Bindless (image, sampler) index pair for a material slot, falling back
  // to the slot's dummy texture when the glTF texture is missing/invalid.
  auto slot_indices = [this, &has_texture](
                          std::int32_t index,
                          const GpuTexture &dummy) -> std::array<std::uint32_t, 2> {
    const GpuTexture &gpu = has_texture(index) ? textures_[static_cast<std::size_t>(index)] : dummy;
    return {gpu.BindlessImageIndex(), gpu.BindlessSamplerIndex()};
  };

  const std::size_t material_count = std::max<std::size_t>(scene.materials.size(), 1);
  const VkDeviceSize material_bytes =
      static_cast<VkDeviceSize>(material_count * sizeof(MaterialData));
  material_buffer_ =
      allocator.CreateBuffer(HostBufferDesc(material_bytes, VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT));
  if (!material_buffer_ || material_buffer_.Mapped() == nullptr) {
    vkr::log::Error("failed to create material SSBO");
    return false;
  }
  auto *material_entries = static_cast<MaterialData *>(material_buffer_.Mapped());
  std::memset(material_entries, 0, static_cast<std::size_t>(material_bytes));
  materials_.clear();
  for (std::size_t material_index = 0; material_index < scene.materials.size(); ++material_index) {
    const GltfMaterial &source = scene.materials[material_index];
    MaterialData &entry = material_entries[material_index];
    std::memcpy(entry.base_color, source.base_color, sizeof(entry.base_color));
    std::memcpy(entry.emissive, source.emissive, sizeof(entry.emissive));
    entry.params0[0] = source.metallic;
    entry.params0[1] = source.roughness;
    entry.params0[2] = source.alpha_cutoff;
    entry.params0[3] = source.normal_scale;
    entry.params1[0] = source.dielectric_f0[0];
    entry.params1[1] = source.dielectric_f0[1];
    entry.params1[2] = source.dielectric_f0[2];
    entry.params1[3] = source.clearcoat;
    entry.params2[0] = source.clearcoat_roughness;
    entry.params2[1] = source.unlit ? 1.0F : 0.0F;
    entry.params2[2] = source.alpha_mode == GltfAlphaMode::kOpaque
                           ? 0.0F
                           : (source.alpha_mode == GltfAlphaMode::kMask ? 1.0F : 2.0F);
    const std::array<std::array<std::uint32_t, 2>, 4> slots = {
        slot_indices(source.base_texture, dummy_srgb_),
        slot_indices(source.metalrough_texture, dummy_linear_),
        slot_indices(source.normal_texture, dummy_normal_),
        slot_indices(source.emissive_texture, dummy_black_),
    };
    for (std::size_t slot = 0; slot < 4; ++slot) {
      entry.texture_indices[slot] = slots[slot][0];
      entry.sampler_indices[slot] = slots[slot][1];
    }
    entry.tex_flags[0] = has_texture(source.base_texture) ? 1U : 0U;
    entry.tex_flags[1] = has_texture(source.metalrough_texture) ? 1U : 0U;
    entry.tex_flags[2] = has_texture(source.normal_texture) ? 1U : 0U;
    entry.tex_flags[3] = has_texture(source.emissive_texture) ? 1U : 0U;
    materials_.push_back(
        GpuMaterial{.alpha_mode = source.alpha_mode, .double_sided = source.double_sided});
  }
  if (!material_buffer_.Flush()) {
    vkr::log::Error("failed to flush material SSBO");
    return false;
  }
  if (!material_pool_) {
    const std::array<VkDescriptorPoolSize, 1> pool_sizes = {
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
    };
    if (material_pool_.Init(device, pool_sizes, 1) != VK_SUCCESS) {
      vkr::log::Error("failed to create material descriptor pool");
      return false;
    }
  }
  material_set_ = material_pool_.Allocate(material_layout);
  if (!material_set_) {
    vkr::log::Error("failed to allocate material descriptor set");
    return false;
  }
  const VkDescriptorBufferInfo buffer_info{material_buffer_.Handle(), 0, VK_WHOLE_SIZE};
  const VkWriteDescriptorSet write{
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstSet = material_set_.Handle(),
      .dstBinding = 0,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
      .pBufferInfo = &buffer_info,
  };
  material_set_.Update(std::span(&write, 1));

  std::size_t primitive_count = 0;
  for (const GltfMesh &mesh : scene.meshes) {
    primitive_count += mesh.primitives.size();
  }
  std::printf(
      "loaded %s: %zu vertices, %zu indices, %zu primitives (%zu meshes, %zu nodes), "
      "%zu materials, %zu textures\n",
      scene.source_path.c_str(), scene.vertices.size(), scene.indices.size(), primitive_count,
      scene.meshes.size(), scene.nodes.size(), scene.materials.size(), scene.textures.size());
  return true;
}

void SceneGpu::Shutdown(BindlessResources &bindless) {
  // Retire bindless registrations while the images are still alive (the
  // writes restore the slot-0 dummies); the containers below then destroy
  // the GPU objects themselves.
  auto unregister_texture = [&bindless](GpuTexture &texture) {
    if (texture.bindless_image) {
      static_cast<void>(bindless.UnregisterSampled(texture.bindless_image));
      texture.bindless_image = {};
    }
    if (texture.bindless_sampler) {
      static_cast<void>(bindless.UnregisterSampler(texture.bindless_sampler));
      texture.bindless_sampler = {};
    }
  };
  for (GpuTexture &texture : textures_) {
    unregister_texture(texture);
  }
  for (GpuTexture *dummy : {&dummy_srgb_, &dummy_linear_, &dummy_black_, &dummy_normal_}) {
    unregister_texture(*dummy);
  }
  material_set_.Reset();
  material_pool_.Reset();
  material_buffer_.Reset();
  materials_.clear();
  textures_.clear();
  dummy_srgb_ = GpuTexture{};
  dummy_linear_ = GpuTexture{};
  dummy_black_ = GpuTexture{};
  dummy_normal_ = GpuTexture{};
  pending_staging_.clear();
  vertex_buffer_.Reset();
  index_buffer_.Reset();
}

}  // namespace vkr
