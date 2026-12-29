#pragma once

#include <bit>
#include <cstdint>

namespace vkr {

// Minimum allocation size for growable GPU/CPU buffers.
inline constexpr std::uint32_t kMinGrowCapacity = 64U;

// Rounds a required capacity up to a power of two (at least
// kMinGrowCapacity) so repeated single-element growth reallocates
// geometrically instead of on every allocation. Values too large to round up
// are returned as-is to avoid overflow.
[[nodiscard]]
constexpr auto GrowCapacity(std::uint32_t required) -> std::uint32_t {
  if (required <= kMinGrowCapacity) {
    return kMinGrowCapacity;
  }
  constexpr std::uint32_t kMaxPowerOfTwo = 1U << 31;
  if (required >= kMaxPowerOfTwo) {
    return required;
  }
  return std::bit_ceil(required);
}

}  // namespace vkr
