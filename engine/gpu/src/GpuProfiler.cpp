#include "gpu/GpuProfiler.hpp"

#include <array>

#include "core/Log.hpp"

namespace vkr {

GpuProfiler::~GpuProfiler() { Shutdown(); }

auto GpuProfiler::Init(const vkw::Device &device) -> bool {
  Shutdown();
  if (query_pool_.Init(device, kMaxSlots * kTimestampCount) != VK_SUCCESS) {
    vkr::log::Error("failed to create timestamp query pool");
    return false;
  }
  return true;
}

void GpuProfiler::Shutdown() { query_pool_.Shutdown(); }

void GpuProfiler::BeginFrame(VkCommandBuffer cmd, std::uint32_t slot, const vkw::Device &device) {
  (void)device;
  if (!query_pool_) {
    return;
  }
  query_pool_.Reset(cmd, slot * kTimestampCount, kTimestampCount);
}

void GpuProfiler::Write(VkCommandBuffer cmd, std::uint32_t slot, std::uint32_t index,
                        const vkw::Device &device) {
  (void)device;
  if (!query_pool_) {
    return;
  }
  query_pool_.Write(cmd, slot * kTimestampCount + index);
}

auto GpuProfiler::ReadPrevious(const vkw::Device &device, std::uint32_t slot, PassTimings &out)
    -> bool {
  if (!query_pool_) {
    return false;
  }
  std::array<std::uint64_t, kTimestampCount> ticks{};
  if (!query_pool_.Read(device, slot * kTimestampCount, kTimestampCount, ticks)) {
    return false;
  }
  const float period_ns = query_pool_.PeriodNs();
  const auto segment = [&ticks, period_ns](std::uint32_t index) -> float {
    return static_cast<float>(static_cast<double>(ticks[index + 1] - ticks[index]) * period_ns
                              / 1e6);
  };
  const float cull = segment(0);
  const float shadow = segment(1);
  const float hiz = segment(2);
  const float gbuffer = segment(3);
  const float ao = segment(4);
  const float lighting = segment(5);
  const float transparency = segment(6);
  const float tonemap = segment(7);
  const float ui = segment(8);
  out = PassTimings{
      .valid = true,
      .cull_ms = cull,
      .shadow_ms = shadow,
      .hiz_ms = hiz,
      .gbuffer_ms = gbuffer,
      .ao_ms = ao,
      .lighting_ms = lighting,
      .transparency_ms = transparency,
      .tonemap_ms = tonemap,
      .ui_ms = ui,
      .total_ms = cull + shadow + hiz + gbuffer + ao + lighting + transparency + tonemap + ui,
  };
  return true;
}

}  // namespace vkr
