#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "gpu/DeletionQueue.hpp"
#include "render/PassLayouts.hpp"
#include "render/ShaderLayout.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"

#include <volk.h>

namespace vkr {

// Per-frame-slot GPU resources: frame UBO + set 0 descriptor set, a
// BDA-addressed instance buffer and indirect argument buffers (one per draw
// category plus shadow). Buffer growth queues the old allocations on the
// timeline deletion queue, so scene reloads never wait for the device.
class FrameResources final {
 public:
  static constexpr std::uint32_t kSlotCount = 2;
  static constexpr std::uint32_t kCategoryCount = 5;
  static constexpr std::uint32_t kArgCount = kCategoryCount + 1;
  static constexpr std::uint32_t kShadowArgIndex = kCategoryCount;

  FrameResources() = default;
  FrameResources(const FrameResources &) = delete;
  auto operator=(const FrameResources &) -> FrameResources & = delete;
  ~FrameResources() = default;

  auto Init(const vkw::Device &device, vkw::Allocator &allocator, const PassLayouts &layouts)
      -> bool;
  void Shutdown();

  auto EnsureDrawCapacity(const vkw::Device &device, vkw::Allocator &allocator,
                          DeletionQueue &deletion, std::uint32_t capacity,
                          std::uint64_t retire_timeline_value) -> bool;

  auto WriteFrameUniforms(std::uint32_t slot, const FrameUniforms &uniforms) -> bool;
  auto WriteInstances(std::uint32_t slot, std::span<const InstanceData> instances) -> bool;
  auto WriteIndirectArgs(std::uint32_t slot, std::uint32_t arg_index,
                         std::span<const VkDrawIndexedIndirectCommand> commands) -> bool;

  [[nodiscard]]
  auto FrameSet(std::uint32_t slot) const -> const vkw::DescriptorSet & {
    return slots_[slot].frame_set;
  }

  [[nodiscard]]
  auto InstanceBuffer(std::uint32_t slot) const -> const vkw::Buffer & {
    return slots_[slot].instances;
  }

  [[nodiscard]]
  auto InstanceAddress(std::uint32_t slot) const -> std::uint64_t {
    return static_cast<std::uint64_t>(slots_[slot].instances.Address());
  }

  [[nodiscard]]
  auto ArgBuffer(std::uint32_t slot, std::uint32_t arg_index) const -> const vkw::Buffer & {
    return slots_[slot].args[arg_index];
  }

  [[nodiscard]]
  auto Capacity() const -> std::uint32_t {
    return draw_capacity_;
  }

 private:
  struct Slot {
    vkw::Buffer frame_ubo;
    vkw::DescriptorSet frame_set;
    vkw::Buffer instances;
    std::array<vkw::Buffer, kArgCount> args;
  };

  vkw::DescriptorPool descriptor_pool_;
  std::array<Slot, kSlotCount> slots_{};
  std::uint32_t draw_capacity_ = 0;
  bool initialized_ = false;
};

}  // namespace vkr
