#include "render/FrameResources.hpp"

#include <algorithm>
#include <memory>

#include "core/GpuCommon.hpp"
#include "core/Log.hpp"

namespace vkr {
namespace {

struct RetiredBuffers {
  std::vector<vkw::Buffer> buffers;
};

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
    for (vkw::Buffer &arg : slot.args) {
      arg.Reset();
    }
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
  for (Slot &slot : slots_) {
    if (slot.instances) {
      retired->buffers.push_back(std::move(slot.instances));
    }
    for (vkw::Buffer &arg : slot.args) {
      if (arg) {
        retired->buffers.push_back(std::move(arg));
      }
    }
    slot.instances = allocator.CreateBuffer(HostBufferDesc(
        static_cast<VkDeviceSize>(new_capacity) * sizeof(InstanceData),
        VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT));
    if (!slot.instances || slot.instances.Address() == 0) {
      vkr::log::Error("failed to create instance data buffer");
      return false;
    }
    for (vkw::Buffer &arg : slot.args) {
      arg = allocator.CreateBuffer(HostBufferDesc(
          static_cast<VkDeviceSize>(new_capacity) * sizeof(VkDrawIndexedIndirectCommand),
          VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT));
      if (!arg) {
        vkr::log::Error("failed to create indirect argument buffer");
        return false;
      }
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

auto FrameResources::WriteIndirectArgs(std::uint32_t slot, std::uint32_t arg_index,
                                       std::span<const VkDrawIndexedIndirectCommand> commands)
    -> bool {
  if (slot >= slots_.size() || arg_index >= kArgCount || !slots_[slot].args[arg_index]) {
    return false;
  }
  if (commands.empty()) {
    return true;
  }
  return slots_[slot].args[arg_index].Write(std::as_bytes(commands));
}

}  // namespace vkr
