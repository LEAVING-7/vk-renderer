#include "gpu/GpuContext.hpp"

#include <array>
#include <span>

#include "core/Log.hpp"
#include "platform/Window.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <volk.h>

namespace vkr {

GpuContext::~GpuContext() { Shutdown(); }

auto GpuContext::Init(Window &window, ScreenshotConfig &screenshot) -> bool {
  if (initialized_) {
    return true;
  }
  window_ = &window;
  if (window.Handle() == nullptr) {
    vkr::log::Error("GpuContext::Init requires a created Window");
    return false;
  }

  Uint32 extension_count = 0;
  const char *const *extensions = SDL_Vulkan_GetInstanceExtensions(&extension_count);
  if (extensions == nullptr) {
    vkr::log::Error("SDL_Vulkan_GetInstanceExtensions failed: {}", SDL_GetError());
    Shutdown();
    return false;
  }

  vkw::InstanceCreateInfo inst_info{
      .app_name = "vk_renderer",
      .instance_extensions = std::span(extensions, extension_count),
      .diagnostic_sink = {.callback = &vkr::log::FrameworkDiagnostic, .user_data = nullptr},
  };
  if (!screenshot.Configure(inst_info)) {
    Shutdown();
    return false;
  }
  if (instance_.Init(inst_info) != VK_SUCCESS) {
    Shutdown();
    return false;
  }

  constexpr std::array<const char *, 1> kDeviceExtensions = {
      VK_KHR_SWAPCHAIN_EXTENSION_NAME,
  };
  if (device_.Init(instance_, vkw::DeviceCreateInfo{.device_extensions = kDeviceExtensions})
      != VK_SUCCESS) {
    Shutdown();
    return false;
  }
  if (!device_.DescriptorIndexingSupported()) {
    vkr::log::Error("device lacks descriptor indexing support required for bindless rendering");
    Shutdown();
    return false;
  }
  if (!SDL_Vulkan_CreateSurface(window.Handle(), instance_.Handle(), nullptr, &surface_)) {
    vkr::log::Error("SDL_Vulkan_CreateSurface failed: {}", SDL_GetError());
    Shutdown();
    return false;
  }
  if (allocator_.Init(device_) != VK_SUCCESS) {
    Shutdown();
    return false;
  }
  if (uploader_.Init(device_, device_.GraphicsQueue()) != VK_SUCCESS) {
    Shutdown();
    return false;
  }
  if (!bindless_.Init(device_, allocator_, uploader_)) {
    Shutdown();
    return false;
  }
  if (!material_table_.Init(allocator_)) {
    Shutdown();
    return false;
  }
  if (!environment_.Bake(device_, allocator_, uploader_, bindless_)) {
    vkr::log::Error("failed to bake environment IBL maps");
    Shutdown();
    return false;
  }
  initialized_ = true;
  return true;
}

void GpuContext::Shutdown() {
  if (device_) {
    device_->vkDeviceWaitIdle(device_.Handle());
  }
  deletion_.Flush();
  if (bindless_.Set()) {
    environment_.Shutdown(bindless_);
  }
  material_table_.Shutdown();
  bindless_.Shutdown();
  uploader_.Shutdown();
  allocator_.Shutdown();
  if (surface_ != VK_NULL_HANDLE) {
    if (instance_) {
      instance_->vkDestroySurfaceKHR(instance_.Handle(), surface_, nullptr);
    }
    surface_ = VK_NULL_HANDLE;
  }
  device_.Shutdown();
  instance_.Shutdown();
  window_ = nullptr;
  initialized_ = false;
}

}  // namespace vkr
