#include "Main.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>

#include "triangle_frag_spv.h"
#include "triangle_vert_spv.h"
#include "vkw/Commands.hpp"
#include "vkw/Common.hpp"
#include "vkw/DebugUtils.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <volk.h>

namespace vkr {

Main::~Main() { Shutdown(false); }

void Main::ParseArgs(int argc, char **argv) {
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
      max_frames_ = std::atoi(argv[++i]);
    } else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
      screenshot_.frames = argv[++i];
    } else if (std::strcmp(argv[i], "--screenshot-dir") == 0 && i + 1 < argc) {
      screenshot_.directory = argv[++i];
    } else if (std::strcmp(argv[i], "--screenshot-format") == 0 && i + 1 < argc) {
      screenshot_.format = argv[++i];
    }
  }
}

auto Main::EnsureFrameResources(std::uint32_t count) -> bool {
  const auto queue_family = device_.GraphicsQueue().family_index;
  while (pools_.size() < count) {
    pools_.emplace_back();
    if (pools_.back().Init(device_, queue_family) != VK_SUCCESS) {
      return false;
    }
    const VkCommandBuffer cmd = pools_.back().Allocate();
    if (cmd == VK_NULL_HANDLE) {
      return false;
    }
    command_buffers_.push_back(cmd);
  }
  return true;
}

auto Main::CreateGraphicsResources(VkExtent2D extent) -> bool {
  if (swapchain_.Init(device_, device_.GraphicsQueue(), surface_, extent, true) != VK_SUCCESS) {
    return false;
  }

  if (pipeline_layout_.Init(device_) != VK_SUCCESS) {
    return false;
  }
  const std::array<VkFormat, 1> color_formats = {swapchain_.Format()};
  if (vkw::GraphicsPipelineBuilder(pipeline_layout_.Handle(), std::span(triangle_vert_spv),
                                   std::span(triangle_frag_spv))
          .ColorFormats(color_formats)
          .Build(device_, pipeline_)
      != VK_SUCCESS) {
    return false;
  }
  vkw::SetObjectName(device_, pipeline_.Handle(), "triangle.pipeline");

  if (frame_sync_.Init(device_, swapchain_.FramesInFlight()) != VK_SUCCESS) {
    return false;
  }
  return EnsureFrameResources(swapchain_.FramesInFlight());
}

auto Main::RecreateSwapchain(VkExtent2D extent) -> bool {
  device_->vkDeviceWaitIdle(device_.Handle());
  if (swapchain_.Recreate(extent, true) != VK_SUCCESS) {
    return false;
  }
  frame_sync_.Shutdown();
  if (frame_sync_.Init(device_, swapchain_.FramesInFlight()) != VK_SUCCESS) {
    return false;
  }
  return EnsureFrameResources(swapchain_.FramesInFlight());
}

auto Main::RenderFrame() -> Result {
  int pixel_width = 0;
  int pixel_height = 0;
  if (!SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height)) {
    vkw::ReportError(device_, "SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
    return Result::kFailure;
  }
  if (pixel_width <= 0 || pixel_height <= 0) {
    SDL_Delay(10);
    return Result::kContinue;
  }

  const VkExtent2D extent{
      .width = static_cast<std::uint32_t>(pixel_width),
      .height = static_cast<std::uint32_t>(pixel_height),
  };
  if (swapchain_.NeedRebuild() || extent.width != swapchain_.Extent().width
      || extent.height != swapchain_.Extent().height) {
    if (!RecreateSwapchain(extent)) {
      return Result::kFailure;
    }
  }

  const auto slot = swapchain_.FrameResourceIndex();
  const auto signal_value = frame_sync_.BeginFrame(slot);
  if (signal_value == 0) {
    return Result::kFailure;
  }

  const auto acquire_result = swapchain_.AcquireNextImage();
  if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
    return Result::kContinue;
  }
  if (acquire_result != VK_SUCCESS && acquire_result != VK_SUBOPTIMAL_KHR) {
    vkw::ReportError(device_, "acquire next image failed ({})", vkw::VkResultName(acquire_result));
    return Result::kFailure;
  }

  const VkCommandBuffer cmd = command_buffers_[slot];
  VKW_ASSERT(device_->vkResetCommandBuffer(cmd, 0) == VK_SUCCESS);
  const VkCommandBufferBeginInfo begin_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
  };
  VKW_ASSERT(device_->vkBeginCommandBuffer(cmd, &begin_info) == VK_SUCCESS);

  vkw::CmdTransitionSwapchainToGeneral(device_, cmd, swapchain_.Image());
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(swapchain_.ImageView(), vkw::ClearColor(0.08F, 0.09F, 0.12F)),
  };
  vkw::CmdBeginRendering(device_, cmd, swapchain_.Extent(), attachments);
  vkw::CmdBindPipeline(device_, cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_.Handle());
  vkw::CmdSetViewportScissor(device_, cmd, swapchain_.Extent());
  vkw::CmdDraw(device_, cmd, 3, 1, 0, 0);
  vkw::CmdEndRendering(device_, cmd);
  vkw::CmdTransitionSwapchainToPresent(device_, cmd, swapchain_.Image());
  VKW_ASSERT(device_->vkEndCommandBuffer(cmd) == VK_SUCCESS);

  const VkSemaphoreSubmitInfo wait_info{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = swapchain_.AcquireSemaphore(),
      .stageMask = vkw::stage::kColorAttachmentOutput,
  };
  const VkSemaphoreSubmitInfo render_done_info{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = swapchain_.PresentSemaphore(),
      .stageMask = vkw::stage::kAllCommands,
  };
  const VkCommandBufferSubmitInfo cmd_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
      .commandBuffer = cmd,
  };
  if (frame_sync_.Submit(slot, signal_value, device_.GraphicsQueue(), std::span(&wait_info, 1),
                         std::span(&cmd_info, 1), std::span(&render_done_info, 1))
      != VK_SUCCESS) {
    return Result::kFailure;
  }

  const auto present_result = swapchain_.Present();
  if (present_result == VK_ERROR_OUT_OF_DATE_KHR) {
    return Result::kContinue;
  }
  if (present_result != VK_SUCCESS && present_result != VK_SUBOPTIMAL_KHR) {
    vkw::ReportError(device_, "present failed ({})", vkw::VkResultName(present_result));
    return Result::kFailure;
  }

  ++frames_presented_;
  if (max_frames_ > 0 && frames_presented_ >= static_cast<std::uint64_t>(max_frames_)) {
    return Result::kSuccess;
  }
  return Result::kContinue;
}

auto Main::Init(int argc, char **argv) -> Result {
  ParseArgs(argc, argv);

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    vkw::ReportError("SDL_Init(SDL_INIT_VIDEO) failed: {}", SDL_GetError());
    return Result::kFailure;
  }
  window_ =
      SDL_CreateWindow("vk-renderer triangle", 1280, 720, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
  if (window_ == nullptr) {
    vkw::ReportError("SDL_CreateWindow failed: {}", SDL_GetError());
    return Result::kFailure;
  }

  Uint32 extension_count = 0;
  const char *const *extensions = SDL_Vulkan_GetInstanceExtensions(&extension_count);
  if (extensions == nullptr) {
    vkw::ReportError("SDL_Vulkan_GetInstanceExtensions failed: {}", SDL_GetError());
    return Result::kFailure;
  }

  vkw::InstanceCreateInfo inst_info{
      .app_name = "vk_renderer",
      .instance_extensions = std::span(extensions, extension_count),
  };
  if (!screenshot_.Configure(inst_info)) {
    return Result::kFailure;
  }
  if (instance_.Init(inst_info) != VK_SUCCESS) {
    return Result::kFailure;
  }

  constexpr std::array<const char *, 1> kDeviceExtensions = {
      VK_KHR_SWAPCHAIN_EXTENSION_NAME,
  };
  if (device_.Init(instance_, vkw::DeviceCreateInfo{.device_extensions = kDeviceExtensions})
      != VK_SUCCESS) {
    return Result::kFailure;
  }

  if (!SDL_Vulkan_CreateSurface(window_, instance_.Handle(), nullptr, &surface_)) {
    vkw::ReportError(instance_, "SDL_Vulkan_CreateSurface failed: {}", SDL_GetError());
    return Result::kFailure;
  }

  int pixel_width = 0;
  int pixel_height = 0;
  if (!SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height) || pixel_width <= 0
      || pixel_height <= 0) {
    vkw::ReportError("invalid window pixel size {}x{}", pixel_width, pixel_height);
    return Result::kFailure;
  }
  const VkExtent2D initial_extent{
      .width = static_cast<std::uint32_t>(pixel_width),
      .height = static_cast<std::uint32_t>(pixel_height),
  };
  if (!CreateGraphicsResources(initial_extent)) {
    return Result::kFailure;
  }
  initialized_ = true;
  return Result::kContinue;
}

auto Main::Iterate() -> Result {
  if (!initialized_) {
    return Result::kFailure;
  }
  return RenderFrame();
}

auto Main::HandleEvent(const SDL_Event &event) -> Result {
  switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      return Result::kSuccess;
    case SDL_EVENT_KEY_DOWN:
      if (event.key.key == SDLK_ESCAPE) {
        return Result::kSuccess;
      }
      break;
    default:
      break;
  }
  return Result::kContinue;
}

void Main::Shutdown(bool success) {
  if (success && initialized_) {
    std::printf("presented %llu frames\n", static_cast<unsigned long long>(frames_presented_));
  }
  initialized_ = false;

  if (device_) {
    device_->vkDeviceWaitIdle(device_.Handle());
  }
  command_buffers_.clear();
  pools_.clear();
  frame_sync_.Shutdown();
  pipeline_.Reset();
  pipeline_layout_.Reset();
  swapchain_.Shutdown();
  if (surface_ != VK_NULL_HANDLE) {
    if (instance_) {
      SDL_Vulkan_DestroySurface(instance_.Handle(), surface_, nullptr);
    }
    surface_ = VK_NULL_HANDLE;
  }
  device_.Shutdown();
  instance_.Shutdown();
  if (window_ != nullptr) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
  }
}

}  // namespace vkr
