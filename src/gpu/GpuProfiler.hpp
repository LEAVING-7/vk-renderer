#pragma once

#include <array>
#include <cstdint>

#include "core/AppState.hpp"
#include "vkw/Device.hpp"

namespace vkr {

// Per-slot timestamp query pools for the main passes. Writes run inside the
// frame command buffer; ReadPrevious is called after FrameSync waited for the
// slot's previous submission.
class GpuProfiler final {
 public:
  static constexpr std::uint32_t kTimestampCount = 10;  // 9 pass segments
  static constexpr std::uint32_t kMaxSlots = 2;

  GpuProfiler() = default;
  GpuProfiler(const GpuProfiler &) = delete;
  auto operator=(const GpuProfiler &) -> GpuProfiler & = delete;
  ~GpuProfiler();

  auto Init(const vkw::Device &device) -> bool;
  void Shutdown();

  void BeginFrame(VkCommandBuffer cmd, std::uint32_t slot, const vkw::Device &device);
  void Write(VkCommandBuffer cmd, std::uint32_t slot, std::uint32_t index,
             const vkw::Device &device);
  auto ReadPrevious(const vkw::Device &device, std::uint32_t slot, PassTimings &out) -> bool;

 private:
  const vkw::Device *device_ = nullptr;
  VkQueryPool pool_ = VK_NULL_HANDLE;
  float period_ns_ = 0.0F;
};

}  // namespace vkr
