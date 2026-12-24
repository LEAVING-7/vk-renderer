#pragma once

#include <cstdint>
#include <functional>

#include "gpu/BindlessResources.hpp"
#include "gpu/DeletionQueue.hpp"
#include "gpu/EnvironmentBaker.hpp"
#include "gpu/MaterialTable.hpp"
#include "platform/Screenshot.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"
#include "vkw/Instance.hpp"

#include <volk.h>

namespace vkr {

class Window;

// Shared GPU context: Vulkan instance/device/surface, allocator/uploader,
// global bindless registry, global material table (BDA), baked IBL
// environment and the timeline deletion queue. Created once by Application
// and shared by scene upload and Renderer.
class GpuContext final {
 public:
  GpuContext() = default;
  GpuContext(const GpuContext &) = delete;
  auto operator=(const GpuContext &) -> GpuContext & = delete;
  ~GpuContext();

  auto Init(Window &window, ScreenshotConfig &screenshot) -> bool;
  void Shutdown();

  [[nodiscard]]
  auto Device() -> vkw::Device & {
    return device_;
  }

  [[nodiscard]]
  auto Device() const -> const vkw::Device & {
    return device_;
  }

  [[nodiscard]]
  auto Surface() const -> VkSurfaceKHR {
    return surface_;
  }

  [[nodiscard]]
  auto Allocator() -> vkw::Allocator & {
    return allocator_;
  }

  [[nodiscard]]
  auto Uploader() -> vkw::Uploader & {
    return uploader_;
  }

  [[nodiscard]]
  auto Bindless() -> BindlessResources & {
    return bindless_;
  }

  [[nodiscard]]
  auto Bindless() const -> const BindlessResources & {
    return bindless_;
  }

  [[nodiscard]]
  auto Materials() -> MaterialTable & {
    return material_table_;
  }

  [[nodiscard]]
  auto Materials() const -> const MaterialTable & {
    return material_table_;
  }

  [[nodiscard]]
  auto Environment() const -> const EnvironmentIndices & {
    return environment_.Indices();
  }

  [[nodiscard]]
  auto Deletion() -> DeletionQueue & {
    return deletion_;
  }

  // Runs deferred resource destructors whose timeline value has completed.
  void CollectGarbage(std::uint64_t completed_value) { deletion_.Collect(completed_value); }

  [[nodiscard]]
  explicit operator bool() const noexcept {
    return static_cast<bool>(device_);
  }

 private:
  Window *window_ = nullptr;
  vkw::Instance instance_;
  vkw::Device device_;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  vkw::Allocator allocator_;
  vkw::Uploader uploader_;
  BindlessResources bindless_;
  MaterialTable material_table_;
  EnvironmentBaker environment_;
  DeletionQueue deletion_;
  bool initialized_ = false;
};

}  // namespace vkr
