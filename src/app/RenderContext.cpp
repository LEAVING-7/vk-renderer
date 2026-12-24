#include "app/RenderContext.hpp"

#include <array>
#include <span>

#include "core/Log.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <volk.h>

namespace vkr {

RenderContext::~RenderContext() { Shutdown(); }

auto RenderContext::Init(ScreenshotConfig &screenshot) -> bool {
  if (initialized_) {
    return true;
  }
  // SDL_Init(SDL_INIT_VIDEO) is owned by the SDL entry point (SdlMain.cpp);
  // this context assumes the video subsystem is already initialized.
  // SDL_WINDOW_HIGH_PIXEL_DENSITY makes the framebuffer match physical
  // pixels on scaled displays (Windows DPI / Android density); portable
  // across SDL targets, unlike Win32-specific DPI APIs.
  window_ =
      SDL_CreateWindow("vk-renderer", 1280, 720,
                       SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  if (window_ == nullptr) {
    vkr::log::Error("SDL_CreateWindow failed: {}", SDL_GetError());
    Shutdown();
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
  // The deferred renderer is built on bindless descriptor arrays (set 2).
  if (!device_.DescriptorIndexingSupported()) {
    vkr::log::Error("device lacks descriptor indexing support required for bindless rendering");
    Shutdown();
    return false;
  }

  if (!SDL_Vulkan_CreateSurface(window_, instance_.Handle(), nullptr, &surface_)) {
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

  const std::array<VkDescriptorSetLayoutBinding, 1> material_bindings = {
      VkDescriptorSetLayoutBinding{
          .binding = 0,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
      },
  };
  if (material_layout_.Init(device_, material_bindings) != VK_SUCCESS) {
    Shutdown();
    return false;
  }
  initialized_ = true;
  return true;
}

void RenderContext::Shutdown() {
  if (device_) {
    device_->vkDeviceWaitIdle(device_.Handle());
  }
  bindless_.Shutdown();
  material_layout_.Reset();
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
  if (window_ != nullptr) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
  }
  initialized_ = false;
}

}  // namespace vkr
