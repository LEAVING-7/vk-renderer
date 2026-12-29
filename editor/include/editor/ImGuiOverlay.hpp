#pragma once

#include "render/Overlay.hpp"

namespace vkr {

// render::Overlay implementation for Dear ImGui: records ImGui's draw data into
// the current render target with dynamic rendering. The editor owns DebugUi and
// ImGuiOverlay; the renderer only knows the abstract RenderOverlay interface.
class ImGuiOverlay final : public RenderOverlay {
 public:
  void Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
              VkImageView target_view) override;
};

}  // namespace vkr
