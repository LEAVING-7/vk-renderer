#pragma once

#include <cstdint>

#include "gpu/BindlessResources.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"

namespace vkr {

struct EnvironmentIndices {
  std::uint32_t prefiltered_cube = 0;
  std::uint32_t prefiltered_sampler = 0;
  std::uint32_t irradiance_cube = 0;
  std::uint32_t irradiance_sampler = 0;
  std::uint32_t dfg_lut = 0;
  std::uint32_t dfg_sampler = 0;
  float prefilter_max_mip = 0.0F;
};

// Bakes the procedural studio environment into a SH9 irradiance cubemap, a
// GGX prefiltered mipmapped cubemap and the split-sum DFG LUT on the GPU,
// then registers the results in the global bindless registry. The temporary
// equirectangular source and bake pipelines are released after the bake.
class EnvironmentBaker final {
 public:
  EnvironmentBaker() = default;
  EnvironmentBaker(const EnvironmentBaker &) = delete;
  auto operator=(const EnvironmentBaker &) -> EnvironmentBaker & = delete;
  ~EnvironmentBaker();

  auto Bake(const vkw::Device &device, vkw::Allocator &allocator, vkw::Uploader &uploader,
            BindlessResources &bindless) -> bool;
  void Shutdown(BindlessResources &bindless);

  [[nodiscard]]
  auto Indices() const -> const EnvironmentIndices & {
    return indices_;
  }

 private:
  void ResetGpu();

  vkw::Image prefiltered_image_;
  vkw::ImageView prefiltered_view_;
  vkw::Sampler prefiltered_sampler_;

  vkw::Image irradiance_image_;
  vkw::ImageView irradiance_view_;
  vkw::Sampler irradiance_sampler_;

  vkw::Image dfg_image_;
  vkw::ImageView dfg_view_;
  vkw::Sampler dfg_sampler_;

  BindlessResources::SampledCubeHandle prefiltered_handle_{};
  BindlessResources::SampledCubeHandle irradiance_handle_{};
  BindlessResources::SampledHandle dfg_handle_{};
  BindlessResources::SamplerHandle prefiltered_sampler_handle_{};
  BindlessResources::SamplerHandle irradiance_sampler_handle_{};
  BindlessResources::SamplerHandle dfg_sampler_handle_{};

  EnvironmentIndices indices_{};
  bool registered_ = false;
};

}  // namespace vkr
