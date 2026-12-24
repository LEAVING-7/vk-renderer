#include "platform/Window.hpp"

#include "core/Log.hpp"

#include <SDL3/SDL.h>

namespace vkr {

Window::~Window() { Shutdown(); }

auto Window::Init(const char *title, int width, int height) -> bool {
  if (window_ != nullptr) {
    return true;
  }
  window_ =
      SDL_CreateWindow(title, width, height,
                       SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  if (window_ == nullptr) {
    vkr::log::Error("SDL_CreateWindow failed: {}", SDL_GetError());
    return false;
  }
  return true;
}

void Window::Shutdown() {
  if (window_ != nullptr) {
    SDL_DestroyWindow(window_);
    window_ = nullptr;
  }
}

auto Window::PixelExtent() const -> VkExtent2D {
  if (window_ == nullptr) {
    return {};
  }
  int width = 0;
  int height = 0;
  if (!SDL_GetWindowSizeInPixels(window_, &width, &height)) {
    return {};
  }
  if (width <= 0 || height <= 0) {
    return {};
  }
  return VkExtent2D{.width = static_cast<std::uint32_t>(width),
                    .height = static_cast<std::uint32_t>(height)};
}

auto Window::DisplayScale() const -> float {
  if (window_ == nullptr) {
    return 1.0F;
  }
  return SDL_GetWindowDisplayScale(window_);
}

}  // namespace vkr
