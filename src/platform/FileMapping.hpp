#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <string>

namespace vkr {

// Read-only memory mapping of a whole file. The mapping is shared so encoded
// image views can outlive the loader call that created them.
class MappedFile final {
 public:
  // Returns nullptr when the file cannot be opened or mapped. An empty file
  // yields a valid mapping with an empty span.
  [[nodiscard]]
  static auto Open(const std::string &path) -> std::shared_ptr<const MappedFile>;

  MappedFile(const MappedFile &) = delete;
  auto operator=(const MappedFile &) -> MappedFile & = delete;
  ~MappedFile();

  [[nodiscard]]
  auto Bytes() const -> std::span<const std::byte> {
    return {data_, size_};
  }

 private:
  MappedFile(const std::byte *data, std::size_t size) noexcept : data_(data), size_(size) {}

  const std::byte *data_ = nullptr;
  std::size_t size_ = 0;
};

}  // namespace vkr
