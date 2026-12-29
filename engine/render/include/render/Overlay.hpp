#pragma once

#include "vkw/Device.hpp"

#include <volk.h>

namespace vkr {

// Abstract overlay contract owned by the renderer. The editor implements it
// (for Dear ImGui) and the runtime passes it through FrameInput; render never
// depends on ImGui or SDL. Record() runs with the target image in
// VK_IMAGE_LAYOUT_GENERAL and an active dynamic-rendering scope is NOT open.
class RenderOverlay {
 public:
  RenderOverlay() = default;
  RenderOverlay(const RenderOverlay &) = delete;
  auto operator=(const RenderOverlay &) -> RenderOverlay & = delete;
  virtual ~RenderOverlay() = default;

  virtual void Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
                      VkImageView target_view) = 0;
};

}  // namespace vkr
