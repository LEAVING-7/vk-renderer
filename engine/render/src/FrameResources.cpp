#include "render/FrameResources.hpp"

#include <algorithm>
#include <cstring>
#include <memory>

#include "core/Grow.hpp"
#include "core/Log.hpp"
#include "gpu/GpuCommon.hpp"

namespace vkr {
namespace {

auto MakeDeviceBuffer(vkw::Allocator &allocator, VkDeviceSize bytes, VkBufferUsageFlags2 usage)
    -> vkw::Buffer {
  return allocator.CreateBuffer(vkw::BufferDesc{
      .size = bytes,
      .usage = usage,
  });
}

}  // namespace

auto FrameResources::Init(const vkw::Device &device, vkw::Allocator &allocator,
                          const PassLayouts &layouts) -> bool {
  Shutdown();
  const std::array<VkDescriptorPoolSize, 1> pool_sizes = {
      VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3 * kSlotCount},
  };
  if (descriptor_pool_.Init(device, pool_sizes, kSlotCount) != VK_SUCCESS) {
    vkr::log::Error("failed to create frame descriptor pool");
    return false;
  }
  for (Slot &slot : slots_) {
    slot.frame_ubo = allocator.CreateBuffer(
        vkw::HostBufferDesc(sizeof(FrameUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT));
    if (!slot.frame_ubo) {
      vkr::log::Error("failed to create frame uniform buffer");
      return false;
    }
    slot.frame_set = descriptor_pool_.Allocate(layouts.FrameLayout());
    if (!slot.frame_set) {
      vkr::log::Error("failed to allocate frame descriptor set");
      return false;
    }
    vkw::DescriptorWriter writer;
    writer
        .UniformBuffer(0, slot.frame_ubo.Handle(), offsetof(FrameUniforms, camera),
                       sizeof(CameraUbo))
        .UniformBuffer(1, slot.frame_ubo.Handle(), offsetof(FrameUniforms, frame),
                       sizeof(FrameData))
        .UniformBuffer(2, slot.frame_ubo.Handle(), offsetof(FrameUniforms, lighting),
                       sizeof(LightingData));
    writer.Update(slot.frame_set);
  }
  initialized_ = true;
  return true;
}

void FrameResources::Shutdown() {
  for (Slot &slot : slots_) {
    slot.frame_set.Reset();
    slot.frame_ubo.Reset();
  }
  for (DrawBuffers &buffers : draw_buffers_) {
    for (vkw::Buffer &buffer : buffers.args) {
      buffer.Reset();
    }
    for (vkw::Buffer &buffer : buffers.counts) {
      buffer.Reset();
    }
    buffers.buckets.Reset();
    buffers.stats.Reset();
  }
  descriptor_pool_.Reset();
  arg_capacity_ = 0;
  count_capacity_ = 0;
  bucket_capacity_ = 0;
  initialized_ = false;
}

auto FrameResources::EnsureDrawCapacity(const vkw::Device &device, vkw::Allocator &allocator,
                                        DeletionQueue &deletion, std::uint32_t arg_capacity,
                                        std::uint32_t count_capacity, std::uint32_t bucket_capacity,
                                        std::uint64_t retire_timeline_value) -> bool {
  const std::uint32_t new_arg_capacity = std::max(GrowCapacity(arg_capacity), arg_capacity_);
  const std::uint32_t new_count_capacity = std::max(GrowCapacity(count_capacity), count_capacity_);
  const std::uint32_t new_bucket_capacity =
      std::max(GrowCapacity(bucket_capacity), bucket_capacity_);
  if (new_arg_capacity == arg_capacity_ && new_count_capacity == count_capacity_
      && new_bucket_capacity == bucket_capacity_) {
    return true;
  }
  const VkDeviceSize arg_bytes =
      static_cast<VkDeviceSize>(new_arg_capacity) * sizeof(VkDrawIndexedIndirectCommand);
  const VkDeviceSize count_bytes =
      static_cast<VkDeviceSize>(new_count_capacity) * sizeof(std::uint32_t);
  const VkDeviceSize bucket_bytes =
      sizeof(BucketTableHeader)
      + static_cast<VkDeviceSize>(new_bucket_capacity) * sizeof(GpuBucketEntry);

  // Build all replacement buffers first; any failure discards only the fresh
  // allocations and leaves the current slot buffers untouched.
  std::array<DrawBuffers, kSlotCount> fresh;
  for (DrawBuffers &slot : fresh) {
    for (std::uint32_t set_index = 0; set_index < static_cast<std::uint32_t>(IndirectSet::kCount);
         ++set_index) {
      slot.args[set_index] = MakeDeviceBuffer(allocator, arg_bytes,
                                              VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT
                                                  | VK_BUFFER_USAGE_2_INDIRECT_BUFFER_BIT
                                                  | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT);
      if (!slot.args[set_index] || slot.args[set_index].Address() == 0) {
        vkr::log::Error("failed to create indirect argument buffer");
        return false;
      }
      slot.counts[set_index] = MakeDeviceBuffer(
          allocator, count_bytes,
          VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_INDIRECT_BUFFER_BIT
              | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT
              | VK_BUFFER_USAGE_2_TRANSFER_DST_BIT);
      if (!slot.counts[set_index] || slot.counts[set_index].Address() == 0) {
        vkr::log::Error("failed to create indirect count buffer");
        return false;
      }
    }
    slot.buckets = allocator.CreateBuffer(vkw::HostBufferDesc(
        bucket_bytes,
        VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT));
    if (!slot.buckets || slot.buckets.Mapped() == nullptr || slot.buckets.Address() == 0) {
      vkr::log::Error("failed to create bucket table buffer");
      return false;
    }
    slot.stats =
        allocator.CreateBuffer(vkw::HostBufferDesc(count_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT));
    if (!slot.stats || slot.stats.Mapped() == nullptr) {
      vkr::log::Error("failed to create frame stats readback buffer");
      return false;
    }
    const std::array<std::uint32_t, kCountEntryCount> zeros{};
    if (!slot.stats.Write(std::span<const std::uint32_t>(zeros))) {
      vkr::log::Error("failed to initialize frame stats readback buffer");
      return false;
    }
  }

  const bool had_buffers = arg_capacity_ > 0 || count_capacity_ > 0 || bucket_capacity_ > 0;
  auto retired = std::make_shared<std::array<DrawBuffers, kSlotCount>>(std::move(draw_buffers_));
  draw_buffers_ = std::move(fresh);
  arg_capacity_ = new_arg_capacity;
  count_capacity_ = new_count_capacity;
  bucket_capacity_ = new_bucket_capacity;
  if (had_buffers) {
    deletion.Defer(retire_timeline_value, [retired]() {});
  }
  (void)device;
  return true;
}

auto FrameResources::WriteFrameUniforms(std::uint32_t slot, const FrameUniforms &uniforms) -> bool {
  if (slot >= slots_.size() || !slots_[slot].frame_ubo) {
    return false;
  }
  return slots_[slot].frame_ubo.Write(std::span(&uniforms, 1));
}

auto FrameResources::WriteBucketTable(std::uint32_t slot, const BucketTableHeader &header,
                                      std::span<const GpuBucketEntry> buckets) -> bool {
  if (slot >= draw_buffers_.size() || !draw_buffers_[slot].buckets
      || draw_buffers_[slot].buckets.Mapped() == nullptr || buckets.size() > bucket_capacity_) {
    return false;
  }
  auto *mapped = static_cast<std::byte *>(draw_buffers_[slot].buckets.Mapped());
  std::memcpy(mapped, &header, sizeof(header));
  if (!buckets.empty()) {
    std::memcpy(mapped + sizeof(BucketTableHeader), buckets.data(), buckets.size_bytes());
  }
  const VkDeviceSize written = sizeof(BucketTableHeader)
                               + static_cast<VkDeviceSize>(buckets.size()) * sizeof(GpuBucketEntry);
  return draw_buffers_[slot].buckets.Flush(0, written);
}

auto FrameResources::ReadStats(std::uint32_t slot, std::array<std::uint32_t, kCountEntryCount> &out)
    -> bool {
  if (slot >= slots_.size() || !draw_buffers_[slot].stats
      || draw_buffers_[slot].stats.Mapped() == nullptr) {
    return false;
  }
  if (!draw_buffers_[slot].stats.Invalidate()) {
    return false;
  }
  std::memcpy(out.data(), draw_buffers_[slot].stats.Mapped(), sizeof(out));
  return true;
}

}  // namespace vkr
