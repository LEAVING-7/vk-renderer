#pragma once

#include <cstdint>
#include <vector>

#include "Screenshot.hpp"
#include "vkw/Commands.hpp"
#include "vkw/Device.hpp"
#include "vkw/FrameSync.hpp"
#include "vkw/Instance.hpp"
#include "vkw/Pipeline.hpp"
#include "vkw/Swapchain.hpp"

struct SDL_Window;
union SDL_Event;

namespace vkr {

// Renderer application state and frame loop. SDL entry-point callbacks live in
// SdlMain.cpp and forward to this class, keeping the SDL_MAIN_USE_CALLBACKS
// scaffolding separate from the actual renderer implementation.
class Main final {
 public:
  enum class Result {
    kContinue,
    kSuccess,
    kFailure,
  };

  Main() = default;
  Main(const Main &) = delete;
  auto operator=(const Main &) -> Main & = delete;
  ~Main();

  auto Init(int argc, char **argv) -> Result;
  auto Iterate() -> Result;
  auto HandleEvent(const SDL_Event &event) -> Result;
  void Shutdown(bool success);

  [[nodiscard]]
  auto FramesPresented() const -> std::uint64_t {
    return frames_presented_;
  }

 private:
  void ParseArgs(int argc, char **argv);
  auto EnsureFrameResources(std::uint32_t count) -> bool;
  auto CreateGraphicsResources(VkExtent2D extent) -> bool;
  auto RecreateSwapchain(VkExtent2D extent) -> bool;
  auto RenderFrame() -> Result;

  SDL_Window *window_ = nullptr;
  vkw::Instance instance_;
  vkw::Device device_;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  vkw::Swapchain swapchain_;
  vkw::PipelineLayout pipeline_layout_;
  vkw::GraphicsPipeline pipeline_;
  vkw::FrameSync frame_sync_;
  std::vector<vkw::CommandPool> pools_;
  std::vector<VkCommandBuffer> command_buffers_;
  ScreenshotConfig screenshot_;
  int max_frames_ = 0;
  std::uint64_t frames_presented_ = 0;
  bool initialized_ = false;
};

}  // namespace vkr
