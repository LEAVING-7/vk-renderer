#pragma once

#include "vkw/Device.hpp"

#include <volk.h>

struct ImDrawData;

namespace vkr {

// Records the Dear ImGui debug overlay into the swapchain image (LOAD, no
// clear). The caller places the tonemap->UI barrier and present transition
// around this pass.
class UiPass final {
 public:
  void Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
              VkImageView swapchain_view, ImDrawData *draw_data) const;
};

}  // namespace vkr
