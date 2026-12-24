#pragma once

#include <array>
#include <cstddef>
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
// BDA-addressed instance buffer, per-draw culling metadata, double-buffered
// indirect argument/count buffers (frustum cull output and Hi-Z occlusion cull
// output) and a host-visible frame stats readback copy. Buffer growth queues
// old allocations on the timeline deletion queue, so scene reloads never wait
// for the device.
class FrameResources final {
 public:
  static constexpr std::uint32_t kSlotCount = 2;
  static constexpr std::uint32_t kCategoryCount = 5;
  static constexpr std::uint32_t kShadowArgIndex = kCategoryCount;
  static constexpr std::uint32_t kArgCount = kCategoryCount + 1;
  // Count buffer entries: [0..kArgCount) draw counts (transparent stores its
  // fixed item count), [5] shadow draw count, [6] visible camera draws,
  // [7] visible camera triangles, [8] shadow draws; padded to 16 entries.
  static constexpr std::uint32_t kVisibleDrawCountIndex = 6;
  static constexpr std::uint32_t kVisibleTriangleIndex = 7;
  static constexpr std::uint32_t kCountEntryCount = 16;

  enum class IndirectSet : std::uint8_t {
    kCull = 0,
    kOcclusion = 1,
  };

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
  auto WriteCullItems(std::uint32_t slot, std::span<const CullItem> items) -> bool;

  // Copies the final GPU count buffer of the last completed frame for `slot`
  // into `out`. Call after FrameSync waited for that slot's previous use.
  auto ReadStats(std::uint32_t slot, std::array<std::uint32_t, kCountEntryCount> &out) -> bool;

  [[nodiscard]]
  auto FrameSet(std::uint32_t slot) const -> const vkw::DescriptorSet & {
    return slots_[slot].frame_set;
  }

  [[nodiscard]]
  auto InstanceAddress(std::uint32_t slot) const -> std::uint64_t {
    return static_cast<std::uint64_t>(slots_[slot].instances.Address());
  }

  [[nodiscard]]
  auto CullItemAddress(std::uint32_t slot) const -> std::uint64_t {
    return static_cast<std::uint64_t>(slots_[slot].cull_items.Address());
  }

  [[nodiscard]]
  auto ArgBuffer(std::uint32_t slot, IndirectSet set) const -> const vkw::Buffer & {
    return slots_[slot].args[static_cast<std::size_t>(set)];
  }

  [[nodiscard]]
  auto ArgAddress(std::uint32_t slot, IndirectSet set) const -> std::uint64_t {
    return static_cast<std::uint64_t>(slots_[slot].args[static_cast<std::size_t>(set)].Address());
  }

  [[nodiscard]]
  auto ArgOffset(std::uint32_t arg_index) const -> VkDeviceSize {
    return static_cast<VkDeviceSize>(arg_index) * draw_capacity_
           * sizeof(VkDrawIndexedIndirectCommand);
  }

  [[nodiscard]]
  auto CountBuffer(std::uint32_t slot, IndirectSet set) const -> const vkw::Buffer & {
    return slots_[slot].counts[static_cast<std::size_t>(set)];
  }

  [[nodiscard]]
  auto CountAddress(std::uint32_t slot, IndirectSet set) const -> std::uint64_t {
    return static_cast<std::uint64_t>(slots_[slot].counts[static_cast<std::size_t>(set)].Address());
  }

  [[nodiscard]]
  auto CountOffset(std::uint32_t arg_index) const -> VkDeviceSize {
    return static_cast<VkDeviceSize>(arg_index) * sizeof(std::uint32_t);
  }

  [[nodiscard]]
  auto StatsBuffer(std::uint32_t slot) const -> const vkw::Buffer & {
    return slots_[slot].stats;
  }

  [[nodiscard]]
  auto Capacity() const -> std::uint32_t {
    return draw_capacity_;
  }

  [[nodiscard]]
  auto CountBufferBytes() const -> VkDeviceSize {
    return static_cast<VkDeviceSize>(kCountEntryCount) * sizeof(std::uint32_t);
  }

 private:
  struct Slot {
    vkw::Buffer frame_ubo;
    vkw::DescriptorSet frame_set;
    vkw::Buffer instances;
    vkw::Buffer cull_items;
    std::array<vkw::Buffer, 2> args;
    std::array<vkw::Buffer, 2> counts;
    vkw::Buffer stats;
  };

  vkw::DescriptorPool descriptor_pool_;
  std::array<Slot, kSlotCount> slots_{};
  std::uint32_t draw_capacity_ = 0;
  bool initialized_ = false;
};

}  // namespace vkr
