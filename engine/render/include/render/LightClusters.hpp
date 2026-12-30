#pragma once

#include <cstddef>
#include <cstdint>

namespace vkr {

// Clustered local-light grid configuration shared between host and shaders.
// The viewport is tiled into square tiles of `tile_size` pixels and the view
// depth range [near, far] is split into logarithmically distributed slices.
// The total cluster count is capped by kClusterMaxCount; larger viewports use
// larger tiles so the per-frame cluster grid buffer has a fixed upper bound.
inline constexpr std::uint32_t kClusterMaxLights = 32;
inline constexpr std::uint32_t kClusterDepthSlices = 24;
inline constexpr std::uint32_t kClusterMaxCount = 32768;
// One count word followed by up to kClusterMaxLights light indices per cluster.
inline constexpr std::uint32_t kClusterWordsPerCell = kClusterMaxLights + 1;
inline constexpr std::size_t kLightClusterBufferBytes =
    static_cast<std::size_t>(kClusterMaxCount) * kClusterWordsPerCell * sizeof(std::uint32_t);

struct LightClusterGrid {
  std::uint32_t tiles_x = 0;
  std::uint32_t tiles_y = 0;
  std::uint32_t slices = 0;
  std::uint32_t tile_size = 0;  // pixels per tile edge
  std::uint32_t cluster_count = 0;
};

inline auto ChooseLightClusterGrid(std::uint32_t width, std::uint32_t height,
                                   std::uint32_t slices = kClusterDepthSlices) -> LightClusterGrid {
  width = width > 0 ? width : 1;
  height = height > 0 ? height : 1;
  slices = slices > 0 ? slices : 1;
  std::uint32_t tile_size = 32;
  LightClusterGrid grid{};
  for (;;) {
    grid.tiles_x = (width + tile_size - 1U) / tile_size;
    grid.tiles_y = (height + tile_size - 1U) / tile_size;
    const std::uint64_t total = static_cast<std::uint64_t>(grid.tiles_x) * grid.tiles_y * slices;
    if (total <= kClusterMaxCount || tile_size >= (1U << 30)) {
      grid.slices = slices;
      grid.tile_size = tile_size;
      grid.cluster_count = static_cast<std::uint32_t>(total);
      break;
    }
    tile_size *= 2U;
  }
  return grid;
}

}  // namespace vkr
