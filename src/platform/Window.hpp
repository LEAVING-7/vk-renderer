#pragma once

#include <cstdint>

#include <volk.h>

struct SDL_Window;

namespace vkr {

// Owns the SDL window. Vulkan instance/surface lifecycle stays in GpuContext;
// this class only wraps the platform window and pixel/DPI queries.
class Window final {
 public:
  Window() = default;
  Window(const Window &) = delete;
  auto operator=(const Window &) -> Window & = delete;
  ~Window();

  auto Init(const char *title, int width, int height) -> bool;
  void Shutdown();

  [[nodiscard]]
  auto Handle() const -> SDL_Window * {
    return window_;
  }

  [[nodiscard]]
  auto PixelExtent() const -> VkExtent2D;

  [[nodiscard]]
  auto DisplayScale() const -> float;

 private:
  SDL_Window *window_ = nullptr;
};

}  // namespace vkr
