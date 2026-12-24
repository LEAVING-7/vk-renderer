#pragma once

#include <cstdint>

#include "platform/Screenshot.hpp"
#include "render/BindlessResources.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"
#include "vkw/Instance.hpp"

struct SDL_Window;

namespace vkr {

// Shared Vulkan platform context: SDL window/surface, instance/device,
// allocator/uploader and the persistent descriptor layouts/bindless registry.
// It is created once by the application and shared by the external scene
// uploader and the renderer; Renderer itself only consumes these resources.
class RenderContext final {
 public:
  RenderContext() = default;
  RenderContext(const RenderContext &) = delete;
  auto operator=(const RenderContext &) -> RenderContext & = delete;
  ~RenderContext();

  auto Init(ScreenshotConfig &screenshot) -> bool;
  void Shutdown();

  [[nodiscard]]
  auto Window() const -> SDL_Window * {
    return window_;
  }

  [[nodiscard]]
  auto Surface() const -> VkSurfaceKHR {
    return surface_;
  }

  [[nodiscard]]
  auto Device() -> vkw::Device & {
    return device_;
  }

  [[nodiscard]]
  auto Device() const -> const vkw::Device & {
    return device_;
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
  auto MaterialLayout() const -> const vkw::DescriptorSetLayout & {
    return material_layout_;
  }

  [[nodiscard]]
  explicit operator bool() const noexcept {
    return static_cast<bool>(device_);
  }

 private:
  SDL_Window *window_ = nullptr;
  vkw::Instance instance_;
  vkw::Device device_;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  vkw::Allocator allocator_;
  vkw::Uploader uploader_;
  BindlessResources bindless_;
  vkw::DescriptorSetLayout material_layout_;
  bool initialized_ = false;
};

}  // namespace vkr
