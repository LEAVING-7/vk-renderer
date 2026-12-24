#include "render/FrameResources.hpp"

#include <algorithm>
#include <cstring>
#include <memory>

#include "core/GpuCommon.hpp"
#include "core/Log.hpp"

namespace vkr {
namespace {

struct RetiredBuffers {
  std::vector<vkw::Buffer> buffers;
};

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
        HostBufferDesc(sizeof(FrameUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT));
    if (!slot.frame_ubo) {
      vkr::log::Error("failed to create frame uniform buffer");
      return false;
    }
    slot.frame_set = descriptor_pool_.Allocate(layouts.FrameLayout());
    if (!slot.frame_set) {
      vkr::log::Error("failed to allocate frame descriptor set");
      return false;
    }
    const VkDescriptorBufferInfo infos[3] = {
        VkDescriptorBufferInfo{slot.frame_ubo.Handle(), offsetof(FrameUniforms, camera),
                               sizeof(CameraUbo)},
        VkDescriptorBufferInfo{slot.frame_ubo.Handle(), offsetof(FrameUniforms, frame),
                               sizeof(FrameData)},
        VkDescriptorBufferInfo{slot.frame_ubo.Handle(), offsetof(FrameUniforms, lighting),
                               sizeof(LightingData)},
    };
    VkWriteDescriptorSet writes[3];
    for (std::uint32_t binding = 0; binding < 3; ++binding) {
      writes[binding] = VkWriteDescriptorSet{
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstSet = slot.frame_set.Handle(),
          .dstBinding = binding,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
          .pBufferInfo = &infos[binding],
      };
    }
    slot.frame_set.Update(std::span(writes, 3));
  }
  initialized_ = true;
  return true;
}

void FrameResources::Shutdown() {
  for (Slot &slot : slots_) {
    slot.frame_set.Reset();
    slot.frame_ubo.Reset();
    slot.instances.Reset();
    slot.cull_items.Reset();
    for (vkw::Buffer &buffer : slot.args) {
      buffer.Reset();
    }
    for (vkw::Buffer &buffer : slot.counts) {
      buffer.Reset();
    }
    slot.stats.Reset();
  }
  descriptor_pool_.Reset();
  draw_capacity_ = 0;
  initialized_ = false;
}

auto FrameResources::EnsureDrawCapacity(const vkw::Device &device, vkw::Allocator &allocator,
                                        DeletionQueue &deletion, std::uint32_t capacity,
                                        std::uint64_t retire_timeline_value) -> bool {
  capacity = std::max(capacity, 1U);
  if (capacity <= draw_capacity_) {
    return true;
  }
  const std::uint32_t new_capacity = std::max(capacity, 64U);
  auto retired = std::make_shared<RetiredBuffers>();
  const VkDeviceSize arg_bytes =
      static_cast<VkDeviceSize>(kArgCount) * new_capacity * sizeof(VkDrawIndexedIndirectCommand);
  const VkDeviceSize count_bytes = CountBufferBytes();
  for (Slot &slot : slots_) {
    const auto retire = [&retired](vkw::Buffer &buffer) {
      if (buffer) {
        retired->buffers.push_back(std::move(buffer));
      }
    };
    retire(slot.instances);
    retire(slot.cull_items);
    for (vkw::Buffer &buffer : slot.args) {
      retire(buffer);
    }
    for (vkw::Buffer &buffer : slot.counts) {
      retire(buffer);
    }
    retire(slot.stats);

    slot.instances = allocator.CreateBuffer(HostBufferDesc(
        static_cast<VkDeviceSize>(new_capacity) * sizeof(InstanceData),
        VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT));
    if (!slot.instances || slot.instances.Address() == 0) {
      vkr::log::Error("failed to create instance data buffer");
      return false;
    }
    slot.cull_items = allocator.CreateBuffer(HostBufferDesc(
        static_cast<VkDeviceSize>(new_capacity) * sizeof(CullItem),
        VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT));
    if (!slot.cull_items || slot.cull_items.Address() == 0) {
      vkr::log::Error("failed to create cull item buffer");
      return false;
    }
    for (std::uint32_t set_index = 0; set_index < 2; ++set_index) {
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
    slot.stats =
        allocator.CreateBuffer(HostBufferDesc(count_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT));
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
  (void)device;
  draw_capacity_ = new_capacity;
  if (!retired->buffers.empty()) {
    deletion.Defer(retire_timeline_value, [retired]() {});
  }
  return true;
}

auto FrameResources::WriteFrameUniforms(std::uint32_t slot, const FrameUniforms &uniforms) -> bool {
  if (slot >= slots_.size() || !slots_[slot].frame_ubo) {
    return false;
  }
  return slots_[slot].frame_ubo.Write(std::span(&uniforms, 1));
}

auto FrameResources::WriteInstances(std::uint32_t slot, std::span<const InstanceData> instances)
    -> bool {
  if (slot >= slots_.size() || !slots_[slot].instances) {
    return false;
  }
  if (instances.empty()) {
    return true;
  }
  return slots_[slot].instances.Write(std::as_bytes(instances));
}

auto FrameResources::WriteCullItems(std::uint32_t slot, std::span<const CullItem> items) -> bool {
  if (slot >= slots_.size() || !slots_[slot].cull_items) {
    return false;
  }
  if (items.empty()) {
    return true;
  }
  return slots_[slot].cull_items.Write(std::as_bytes(items));
}

auto FrameResources::ReadStats(std::uint32_t slot, std::array<std::uint32_t, kCountEntryCount> &out)
    -> bool {
  if (slot >= slots_.size() || !slots_[slot].stats || slots_[slot].stats.Mapped() == nullptr) {
    return false;
  }
  if (!slots_[slot].stats.Invalidate()) {
    return false;
  }
  std::memcpy(out.data(), slots_[slot].stats.Mapped(), sizeof(out));
  return true;
}

}  // namespace vkr
