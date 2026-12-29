#pragma once

#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace vkr {

// Generational handle: `index` selects a storage slot, `generation` guards
// against stale handles after the slot has been destroyed and reused.
template <class Tag>
struct Handle {
  static constexpr std::uint32_t kInvalidIndex = std::numeric_limits<std::uint32_t>::max();
  std::uint32_t index = kInvalidIndex;
  std::uint32_t generation = 0;

  [[nodiscard]]
  explicit operator bool() const {
    return index != kInvalidIndex;
  }

  friend auto operator==(const Handle &, const Handle &) -> bool = default;
};

template <class Tag, class T>
class HandleTable final {
 public:
  struct Slot {
    T value{};
    std::uint32_t generation = 1;
    bool alive = false;
  };

  auto Create(T value) -> Handle<Tag> {
    std::uint32_t index = 0;
    if (!free_.empty()) {
      index = free_.back();
      free_.pop_back();
      slots_[index].value = std::move(value);
      slots_[index].alive = true;
    } else {
      index = static_cast<std::uint32_t>(slots_.size());
      slots_.push_back(Slot{.value = std::move(value), .generation = 1, .alive = true});
    }
    return Handle<Tag>{.index = index, .generation = slots_[index].generation};
  }

  void Destroy(Handle<Tag> handle) {
    if (!contains(handle)) {
      return;
    }
    Slot &slot = slots_[handle.index];
    slot.alive = false;
    slot.value = T{};
    ++slot.generation;
    if (slot.generation == 0) {
      slot.generation = 1;
    }
    free_.push_back(handle.index);
  }

  [[nodiscard]]
  auto Contains(Handle<Tag> handle) const -> bool {
    return contains(handle);
  }

  [[nodiscard]]
  auto Get(Handle<Tag> handle) -> T * {
    return contains(handle) ? &slots_[handle.index].value : nullptr;
  }

  [[nodiscard]]
  auto Get(Handle<Tag> handle) const -> const T * {
    return contains(handle) ? &slots_[handle.index].value : nullptr;
  }

  // Moves the value out and destroys the slot (invalidating `handle`).
  auto Take(Handle<Tag> handle, T &out) -> bool {
    if (!contains(handle)) {
      return false;
    }
    out = std::move(slots_[handle.index].value);
    Destroy(handle);
    return true;
  }

  [[nodiscard]]
  auto Slots() -> std::vector<Slot> & {
    return slots_;
  }

  [[nodiscard]]
  auto Slots() const -> const std::vector<Slot> & {
    return slots_;
  }

  void Clear() {
    slots_.clear();
    free_.clear();
  }

 private:
  [[nodiscard]]
  auto contains(Handle<Tag> handle) const -> bool {
    return handle.index < slots_.size() && slots_[handle.index].alive
           && slots_[handle.index].generation == handle.generation;
  }

  std::vector<Slot> slots_;
  std::vector<std::uint32_t> free_;
};

}  // namespace vkr
