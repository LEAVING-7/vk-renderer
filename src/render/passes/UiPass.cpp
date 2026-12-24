#include "render/passes/UiPass.hpp"

#include <array>

#include "vkw/Commands.hpp"

#include <imgui_impl_vulkan.h>

namespace vkr {

void UiPass::Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
                    VkImageView swapchain_view, ImDrawData *draw_data) const {
  if (draw_data == nullptr) {
    return;
  }
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(swapchain_view, vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F),
                               VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                               VK_IMAGE_LAYOUT_GENERAL),
  };
  vkw::CmdBeginRendering(device, cmd, extent, attachments);
  vkw::CmdSetViewportScissor(device, cmd, extent);
  ImGui_ImplVulkan_RenderDrawData(draw_data, cmd);
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
