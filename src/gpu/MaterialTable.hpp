#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"

namespace vkr {

// GLSL layout mirror of the global material table entry (176 bytes).
struct MaterialData {
  float base_color[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  float emissive[4] = {};
  float params0[4] = {};  // metallic, roughness, alpha_cutoff, normal_scale
  float params1[4] = {};  // dielectric F0 rgb, clearcoat
  float params2[4] = {};  // clearcoat_roughness, unlit, alpha mode, occlusion_strength
  std::uint32_t texture_indices[4] = {};
  std::uint32_t sampler_indices[4] = {};
  std::uint32_t tex_flags[4] = {};
  std::uint32_t texture_indices2[4] = {};  // x: occlusion
  std::uint32_t sampler_indices2[4] = {};
  std::uint32_t tex_flags2[4] = {};
};

static_assert(sizeof(MaterialData) == 176);

// Global material SSBO accessed through buffer device address. The buffer is
// allocated once by GpuContext and never reallocated; scenes reserve
// contiguous entry ranges and release them after the GPU retires them.
class MaterialTable final {
 public:
  static constexpr std::uint32_t kMaxMaterials = 4096;

  MaterialTable() = default;
  MaterialTable(const MaterialTable &) = delete;
  auto operator=(const MaterialTable &) -> MaterialTable & = delete;
  ~MaterialTable();

  auto Init(vkw::Allocator &allocator) -> bool;
  void Shutdown();

  // Reserves `count` contiguous entries; returns UINT32_MAX on exhaustion.
  [[nodiscard]]
  auto Allocate(std::uint32_t count) -> std::uint32_t;

  // Copies `entries` into the reserved range and flushes host writes.
  auto Write(std::uint32_t base, std::span<const MaterialData> entries) -> bool;

  // Returns a previously allocated range to the free list. Call only after
  // in-flight frames referencing the range have retired.
  void Release(std::uint32_t base, std::uint32_t count);

  [[nodiscard]]
  auto Address() const -> std::uint64_t {
    return address_;
  }

 private:
  struct Range {
    std::uint32_t begin = 0;
    std::uint32_t end = 0;
  };

  vkw::Buffer buffer_;
  std::uint64_t address_ = 0;
  std::vector<Range> free_ranges_;
};

}  // namespace vkr
