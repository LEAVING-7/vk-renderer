#include "gpu/GpuProfiler.hpp"

#include <array>

#include "core/Log.hpp"

namespace vkr {

GpuProfiler::~GpuProfiler() { Shutdown(); }

auto GpuProfiler::Init(const vkw::Device &device) -> bool {
  Shutdown();
  device_ = &device;
  period_ns_ = device.Properties().limits.timestampPeriod;
  if (!(period_ns_ > 0.0F)) {
    return true;  // timestamps unavailable: profiling becomes a no-op
  }
  const VkQueryPoolCreateInfo info{
      .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
      .queryType = VK_QUERY_TYPE_TIMESTAMP,
      .queryCount = kMaxSlots * kTimestampCount,
  };
  if (device->vkCreateQueryPool(device.Handle(), &info, nullptr, &pool_) != VK_SUCCESS) {
    vkr::log::Error("failed to create timestamp query pool");
    return false;
  }
  device->vkResetQueryPool(device.Handle(), pool_, 0, info.queryCount);
  return true;
}

void GpuProfiler::Shutdown() {
  if (device_ != nullptr && pool_ != VK_NULL_HANDLE) {
    device_->DevTable().vkDestroyQueryPool(device_->Handle(), pool_, nullptr);
  }
  pool_ = VK_NULL_HANDLE;
  device_ = nullptr;
  period_ns_ = 0.0F;
}

void GpuProfiler::BeginFrame(VkCommandBuffer cmd, std::uint32_t slot, const vkw::Device &device) {
  if (pool_ == VK_NULL_HANDLE) {
    return;
  }
  device->vkCmdResetQueryPool(cmd, pool_, slot * kTimestampCount, kTimestampCount);
}

void GpuProfiler::Write(VkCommandBuffer cmd, std::uint32_t slot, std::uint32_t index,
                        const vkw::Device &device) {
  if (pool_ == VK_NULL_HANDLE) {
    return;
  }
  device->vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, pool_,
                              slot * kTimestampCount + index);
}

auto GpuProfiler::ReadPrevious(const vkw::Device &device, std::uint32_t slot, PassTimings &out)
    -> bool {
  if (pool_ == VK_NULL_HANDLE) {
    return false;
  }
  std::array<std::uint64_t, kTimestampCount> ticks{};
  const VkResult result = device->vkGetQueryPoolResults(
      device.Handle(), pool_, slot * kTimestampCount, kTimestampCount, sizeof(ticks), ticks.data(),
      sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
  if (result != VK_SUCCESS) {
    return false;
  }
  const auto segment = [this, &ticks](std::uint32_t index) -> float {
    return static_cast<float>(static_cast<double>(ticks[index + 1] - ticks[index]) * period_ns_
                              / 1e6);
  };
  const float shadow = segment(0);
  const float gbuffer = segment(1);
  const float ao = segment(2);
  const float lighting = segment(3);
  const float transparency = segment(4);
  const float tonemap = segment(5);
  const float ui = segment(6);
  out = PassTimings{
      .valid = true,
      .shadow_ms = shadow,
      .gbuffer_ms = gbuffer,
      .ao_ms = ao,
      .lighting_ms = lighting,
      .transparency_ms = transparency,
      .tonemap_ms = tonemap,
      .ui_ms = ui,
      .total_ms = shadow + gbuffer + ao + lighting + transparency + tonemap + ui,
  };
  return true;
}

}  // namespace vkr
