#include "gpu/MaterialTable.hpp"

#include <algorithm>
#include <cstring>

#include "core/Log.hpp"
#include "gpu/GpuCommon.hpp"

namespace vkr {

MaterialTable::~MaterialTable() { Shutdown(); }

auto MaterialTable::Init(vkw::Allocator &allocator) -> bool {
  Shutdown();
  const VkDeviceSize bytes =
      static_cast<VkDeviceSize>(kMaxMaterials) * static_cast<VkDeviceSize>(kMaterialSlotBytes);
  buffer_ = allocator.CreateBuffer(vkw::HostBufferDesc(
      bytes, VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT));
  if (!buffer_ || buffer_.Mapped() == nullptr || buffer_.Address() == 0) {
    vkr::log::Error("failed to create global material table buffer");
    Shutdown();
    return false;
  }
  address_ = static_cast<std::uint64_t>(buffer_.Address());
  free_ranges_ = {Range{.begin = 0, .end = kMaxMaterials}};
  return true;
}

void MaterialTable::Shutdown() {
  buffer_.Reset();
  address_ = 0;
  free_ranges_.clear();
}

auto MaterialTable::Allocate(std::uint32_t count) -> std::uint32_t {
  if (count == 0) {
    return 0;
  }
  for (std::size_t i = 0; i < free_ranges_.size(); ++i) {
    Range &range = free_ranges_[i];
    if (range.end - range.begin >= count) {
      const std::uint32_t base = range.begin;
      range.begin += count;
      if (range.begin == range.end) {
        free_ranges_.erase(free_ranges_.begin() + static_cast<std::ptrdiff_t>(i));
      }
      return base;
    }
  }
  return UINT32_MAX;
}

auto MaterialTable::Write(std::uint32_t base, std::span<const std::byte> params) -> bool {
  if (!buffer_ || buffer_.Mapped() == nullptr || base >= kMaxMaterials
      || params.size() > kMaterialSlotBytes) {
    return false;
  }
  auto *mapped = static_cast<std::byte *>(buffer_.Mapped());
  std::byte *slot = mapped + static_cast<std::size_t>(base) * kMaterialSlotBytes;
  std::memset(slot, 0, kMaterialSlotBytes);
  if (!params.empty()) {
    std::memcpy(slot, params.data(), params.size());
  }
  return buffer_.Flush(static_cast<VkDeviceSize>(base) * kMaterialSlotBytes, kMaterialSlotBytes);
}

auto MaterialTable::Write(std::uint32_t base, std::span<const MaterialData> entries) -> bool {
  if (!buffer_ || buffer_.Mapped() == nullptr || entries.empty()
      || base + entries.size() > kMaxMaterials) {
    return false;
  }
  auto *mapped = static_cast<std::byte *>(buffer_.Mapped());
  for (std::size_t i = 0; i < entries.size(); ++i) {
    std::byte *slot = mapped + static_cast<std::size_t>(base + i) * kMaterialSlotBytes;
    std::memset(slot, 0, kMaterialSlotBytes);
    std::memcpy(slot, &entries[i], sizeof(MaterialData));
  }
  return buffer_.Flush(static_cast<VkDeviceSize>(base) * kMaterialSlotBytes,
                       static_cast<VkDeviceSize>(entries.size()) * kMaterialSlotBytes);
}

void MaterialTable::Release(std::uint32_t base, std::uint32_t count) {
  if (count == 0) {
    return;
  }
  Range released{.begin = base, .end = base + count};
  auto it = std::lower_bound(
      free_ranges_.begin(), free_ranges_.end(), released.begin,
      [](const Range &range, std::uint32_t value) -> bool { return range.begin < value; });
  free_ranges_.insert(it, released);
  // Coalesce adjacent free ranges.
  for (std::size_t i = 1; i < free_ranges_.size();) {
    if (free_ranges_[i - 1].end == free_ranges_[i].begin) {
      free_ranges_[i - 1].end = free_ranges_[i].end;
      free_ranges_.erase(free_ranges_.begin() + static_cast<std::ptrdiff_t>(i));
    } else {
      ++i;
    }
  }
}

}  // namespace vkr
