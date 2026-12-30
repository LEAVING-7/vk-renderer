#include "core/DeletionQueue.hpp"

#include <utility>

namespace vkr {

void DeletionQueue::Defer(std::uint64_t timeline_value, std::function<void()> deleter) {
  if (!deleter) {
    return;
  }
  if (timeline_value == 0) {
    deleter();
    return;
  }
  entries_.push_back(Entry{.value = timeline_value, .deleter = std::move(deleter)});
}

void DeletionQueue::Collect(std::uint64_t completed_value) {
  std::size_t keep = 0;
  for (std::size_t i = 0; i < entries_.size(); ++i) {
    if (entries_[i].value <= completed_value) {
      entries_[i].deleter();
    } else {
      if (keep != i) {
        entries_[keep] = std::move(entries_[i]);
      }
      ++keep;
    }
  }
  entries_.resize(keep);
}

void DeletionQueue::Flush() {
  std::vector<Entry> pending;
  pending.swap(entries_);
  for (Entry &entry : pending) {
    entry.deleter();
  }
}

}  // namespace vkr
