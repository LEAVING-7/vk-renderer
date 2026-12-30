#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "core/DeletionQueue.hpp"
#include "gpu/GpuCommon.hpp"
#include "render/PassLayouts.hpp"
#include "render/ShaderLayout.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"

#include <volk.h>

namespace vkr {

// Per-frame-slot frame resources: frame UBO + set 0 descriptor set, indirect
// argument/count buffers for the frustum/shadow cull, Hi-Z occlusion phase 1
// and phase 2 listings, the GPU bucket table consumed by the cull shaders, and
// a host-visible frame stats readback copy. Buffer growth builds the
// replacement set completely before swapping, then queues old allocations on
// the timeline deletion queue, so scene reloads never wait for the device and
// allocation failures leave the current state intact.
class FrameResources final {
 public:
  static constexpr std::uint32_t kSlotCount = 2;
  // Stats snapshot layout: [0] visible camera draws, [1] visible camera
  // triangles, [2] total shadow draws; padded to 16 entries.
  static constexpr std::uint32_t kVisibleDrawCountIndex = 0;
  static constexpr std::uint32_t kVisibleTriangleIndex = 1;
  static constexpr std::uint32_t kShadowDrawCountIndex = 2;
  static constexpr std::uint32_t kCountEntryCount = 16;

  enum class IndirectSet : std::uint8_t {
    kCull = 0,
    kOcclusion = 1,
    kPrevious = 2,
    kCount = 3,
  };

  FrameResources() = default;
  FrameResources(const FrameResources &) = delete;
  auto operator=(const FrameResources &) -> FrameResources & = delete;
  ~FrameResources() = default;

  auto Init(const vkw::Device &device, vkw::Allocator &allocator, const PassLayouts &layouts)
      -> bool;
  void Shutdown();

  auto EnsureDrawCapacity(const vkw::Device &device, vkw::Allocator &allocator,
                          DeletionQueue &deletion, std::uint32_t arg_capacity,
                          std::uint32_t count_capacity, std::uint32_t bucket_capacity,
                          std::uint64_t retire_timeline_value) -> bool;

  auto WriteFrameUniforms(std::uint32_t slot, const FrameUniforms &uniforms) -> bool;
  auto WriteBucketTable(std::uint32_t slot, const BucketTableHeader &header,
                        std::span<const GpuBucketEntry> buckets) -> bool;

  // Copies the final GPU stat counters of the last completed frame for `slot`
  // into `out`. Call after FrameSync waited for that slot's previous use.
  auto ReadStats(std::uint32_t slot, std::array<std::uint32_t, kCountEntryCount> &out) -> bool;

  [[nodiscard]]
  auto FrameSet(std::uint32_t slot) const -> const vkw::DescriptorSet & {
    return slots_[slot].frame_set;
  }

  [[nodiscard]]
  auto ArgBuffer(std::uint32_t slot, IndirectSet set) const -> const vkw::Buffer & {
    return draw_buffers_[slot].args[static_cast<std::size_t>(set)];
  }

  [[nodiscard]]
  auto ArgAddress(std::uint32_t slot, IndirectSet set) const -> std::uint64_t {
    return static_cast<std::uint64_t>(
        draw_buffers_[slot].args[static_cast<std::size_t>(set)].Address());
  }

  [[nodiscard]]
  auto ArgByteOffset(std::uint32_t command_index) const -> VkDeviceSize {
    return static_cast<VkDeviceSize>(command_index) * sizeof(VkDrawIndexedIndirectCommand);
  }

  [[nodiscard]]
  auto CountBuffer(std::uint32_t slot, IndirectSet set) const -> const vkw::Buffer & {
    return draw_buffers_[slot].counts[static_cast<std::size_t>(set)];
  }

  [[nodiscard]]
  auto CountAddress(std::uint32_t slot, IndirectSet set) const -> std::uint64_t {
    return static_cast<std::uint64_t>(
        draw_buffers_[slot].counts[static_cast<std::size_t>(set)].Address());
  }

  [[nodiscard]]
  auto CountByteOffset(std::uint32_t count_index) const -> VkDeviceSize {
    return static_cast<VkDeviceSize>(count_index) * sizeof(std::uint32_t);
  }

  [[nodiscard]]
  auto BucketAddress(std::uint32_t slot) const -> std::uint64_t {
    return static_cast<std::uint64_t>(draw_buffers_[slot].buckets.Address());
  }

  [[nodiscard]]
  auto StatsBuffer(std::uint32_t slot) const -> const vkw::Buffer & {
    return draw_buffers_[slot].stats;
  }

  [[nodiscard]]
  auto ArgCapacity() const -> std::uint32_t {
    return arg_capacity_;
  }

  [[nodiscard]]
  auto CountCapacity() const -> std::uint32_t {
    return count_capacity_;
  }

  [[nodiscard]]
  auto BucketCapacity() const -> std::uint32_t {
    return bucket_capacity_;
  }

  [[nodiscard]]
  auto CountBufferBytes() const -> VkDeviceSize {
    return static_cast<VkDeviceSize>(count_capacity_) * sizeof(std::uint32_t);
  }

 private:
  struct Slot {
    vkw::Buffer frame_ubo;
    vkw::DescriptorSet frame_set;
  };

  struct DrawBuffers {
    std::array<vkw::Buffer, static_cast<std::size_t>(IndirectSet::kCount)> args;
    std::array<vkw::Buffer, static_cast<std::size_t>(IndirectSet::kCount)> counts;
    vkw::Buffer buckets;
    vkw::Buffer stats;
  };

  vkw::DescriptorPool descriptor_pool_;
  std::array<Slot, kSlotCount> slots_{};
  std::array<DrawBuffers, kSlotCount> draw_buffers_{};
  std::uint32_t arg_capacity_ = 0;
  std::uint32_t count_capacity_ = 0;
  std::uint32_t bucket_capacity_ = 0;
  bool initialized_ = false;
};

}  // namespace vkr
