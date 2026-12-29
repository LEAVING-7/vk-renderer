#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace vkr {

// Allocates aligned byte ranges from a growable virtual address space. Freed
// ranges are reused first-fit and coalesced with neighbors; offsets of live
// allocations never move when the high-water mark grows. Pure CPU so arena
// bookkeeping can be tested without a device.
class RangeAllocator final {
 public:
  struct Range {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;

    [[nodiscard]]
    auto Valid() const -> bool {
      return size != 0;
    }
  };

  explicit RangeAllocator(std::uint64_t alignment = 16) noexcept
      : alignment_(std::max<std::uint64_t>(alignment, 1)) {}

  auto Allocate(std::uint64_t size) -> Range {
    if (size == 0) {
      return {};
    }
    const std::uint64_t granted = AlignUp(size);
    for (std::size_t i = 0; i < free_ranges_.size(); ++i) {
      const FreeRange range = free_ranges_[i];
      const std::uint64_t origin = AlignUp(range.begin);
      if (origin > range.end || range.end - origin < granted) {
        continue;
      }
      free_ranges_.erase(free_ranges_.begin() + static_cast<std::ptrdiff_t>(i));
      if (range.begin < origin) {
        InsertFreeRange({range.begin, origin});
      }
      const std::uint64_t end = origin + granted;
      if (end < range.end) {
        InsertFreeRange({end, range.end});
      }
      in_use_ += granted;
      ++live_count_;
      return Range{.offset = origin, .size = granted};
    }
    const std::uint64_t origin = AlignUp(high_water_);
    const std::uint64_t end = origin + granted;
    high_water_ = std::max(high_water_, end);
    in_use_ += granted;
    ++live_count_;
    return Range{.offset = origin, .size = granted};
  }

  void Free(Range range) {
    if (!range.Valid()) {
      return;
    }
    if (range.size > in_use_) {
      return;
    }
    in_use_ -= range.size;
    if (live_count_ > 0) {
      --live_count_;
    }
    InsertFreeRange({range.offset, range.offset + range.size});
  }

  void Reset() {
    free_ranges_.clear();
    high_water_ = 0;
    in_use_ = 0;
    live_count_ = 0;
  }

  [[nodiscard]]
  auto Alignment() const -> std::uint64_t {
    return alignment_;
  }

  // One past the highest offset ever allocated since construction / Reset.
  [[nodiscard]]
  auto HighWater() const -> std::uint64_t {
    return high_water_;
  }

  [[nodiscard]]
  auto InUse() const -> std::uint64_t {
    return in_use_;
  }

  [[nodiscard]]
  auto LiveCount() const -> std::size_t {
    return live_count_;
  }

  [[nodiscard]]
  auto Empty() const -> bool {
    return live_count_ == 0;
  }

 private:
  struct FreeRange {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
  };

  [[nodiscard]]
  auto AlignUp(std::uint64_t value) const -> std::uint64_t {
    const std::uint64_t remainder = value % alignment_;
    return remainder == 0 ? value : value + (alignment_ - remainder);
  }

  void InsertFreeRange(FreeRange range) {
    if (range.begin >= range.end) {
      return;
    }
    auto it = std::lower_bound(
        free_ranges_.begin(), free_ranges_.end(), range.begin,
        [](const FreeRange &candidate, std::uint64_t begin) -> bool {
          return candidate.begin < begin;
        });
    free_ranges_.insert(it, range);
    for (std::size_t i = 1; i < free_ranges_.size();) {
      if (free_ranges_[i - 1].end == free_ranges_[i].begin) {
        free_ranges_[i - 1].end = free_ranges_[i].end;
        free_ranges_.erase(free_ranges_.begin() + static_cast<std::ptrdiff_t>(i));
      } else {
        ++i;
      }
    }
  }

  std::uint64_t alignment_ = 16;
  std::uint64_t high_water_ = 0;
  std::uint64_t in_use_ = 0;
  std::size_t live_count_ = 0;
  std::vector<FreeRange> free_ranges_;
};

}  // namespace vkr
