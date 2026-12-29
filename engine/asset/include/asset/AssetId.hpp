#pragma once

#include <cstdint>
#include <functional>

namespace vkr {

// Stable asset identifier independent of storage paths at runtime. Model ids
// hash the canonical source path; mesh/material/texture ids are derived from
// their owning model id.
struct AssetId {
  std::uint64_t value = 0;

  [[nodiscard]]
  auto Valid() const -> bool {
    return value != 0;
  }

  friend auto operator==(const AssetId &, const AssetId &) -> bool = default;
};

struct AssetIdHash {
  auto operator()(const AssetId &id) const noexcept -> std::size_t {
    return std::hash<std::uint64_t>{}(id.value);
  }
};

enum class AssetKind : std::uint8_t {
  kModel = 0,
  kMesh,
  kMaterial,
  kTexture,
};

enum class AssetState : std::uint8_t {
  kMissing = 0,
  kLoading,
  kReady,
  kFailed,
};

}  // namespace vkr
