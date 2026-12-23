#pragma once

#include "Win32Window.hpp"
#include "vkw/Instance.hpp"

namespace vkr {

// Creates a VkSurfaceKHR for the window. Asserts on failure.
auto CreateWin32Surface(const vkw::Instance &inst, const Win32Window &window) -> VkSurfaceKHR;

}  // namespace vkr
