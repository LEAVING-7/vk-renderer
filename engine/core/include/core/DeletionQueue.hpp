#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace vkr {

// Retires resources against monotonic timeline values (e.g. a Vulkan frame
// timeline semaphore). Independent of any GPU API: the owner collects the
// queue with the timeline's current completed value (e.g. each frame and
// before shutdown); anything whose submission value has completed is
// destroyed without stalling.
class DeletionQueue final {
 public:
  // Defers `deleter` until the timeline reaches `timeline_value`. Value 0
  // (nothing submitted yet) executes immediately.
  void Defer(std::uint64_t timeline_value, std::function<void()> deleter);

  // Runs and removes every entry whose value is <= `completed_value`.
  void Collect(std::uint64_t completed_value);

  // Runs every pending entry (use only when the device is known idle).
  void Flush();

  [[nodiscard]]
  auto Pending() const -> std::size_t {
    return entries_.size();
  }

 private:
  struct Entry {
    std::uint64_t value = 0;
    std::function<void()> deleter;
  };

  std::vector<Entry> entries_;
};

}  // namespace vkr
