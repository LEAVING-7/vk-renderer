#pragma once

#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

namespace vkr {

// Shared set layouts and pipeline layout for every render pass:
//   set 0: frame UBOs (allocated descriptor sets per frame slot)
//   set 1: pass inputs (push descriptors, written per pass)
//   set 2: bindless sampled images/samplers (persistent context set)
// Push constants: 128-byte vertex block (highlight transform / shadow matrix).
// Compute culling uses its own layout with a compute-stage push constant range.
class PassLayouts final {
 public:
  PassLayouts() = default;
  PassLayouts(const PassLayouts &) = delete;
  auto operator=(const PassLayouts &) -> PassLayouts & = delete;
  ~PassLayouts() = default;

  auto Init(const vkw::Device &device, const vkw::DescriptorSetLayout &bindless_layout) -> bool;
  void Shutdown();

  [[nodiscard]]
  auto FrameLayout() const -> const vkw::DescriptorSetLayout & {
    return frame_layout_;
  }

  [[nodiscard]]
  auto PassLayout() const -> const vkw::DescriptorSetLayout & {
    return pass_layout_;
  }

  [[nodiscard]]
  auto Layout() const -> const vkw::PipelineLayout & {
    return layout_;
  }

 private:
  vkw::DescriptorSetLayout frame_layout_;
  vkw::DescriptorSetLayout pass_layout_;
  vkw::PipelineLayout layout_;
};

}  // namespace vkr
