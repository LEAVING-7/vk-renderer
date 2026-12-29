#include "editor/ImGuiOverlay.hpp"

#include <array>

#include "vkw/Commands.hpp"

#include <imgui.h>
#include <imgui_impl_vulkan.h>

namespace vkr {

void ImGuiOverlay::Record(VkCommandBuffer cmd, const vkw::Device &device, VkExtent2D extent,
                          VkImageView target_view) {
  ImDrawData *draw_data = ImGui::GetDrawData();
  if (draw_data == nullptr) {
    return;
  }
  const std::array<VkRenderingAttachmentInfo, 1> attachments = {
      vkw::MakeColorAttachment(target_view, vkw::ClearColor(0.0F, 0.0F, 0.0F, 1.0F),
                               VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                               VK_IMAGE_LAYOUT_GENERAL),
  };
  vkw::CmdBeginRendering(device, cmd, extent, attachments);
  vkw::CmdSetViewportScissor(device, cmd, extent);
  ImGui_ImplVulkan_RenderDrawData(draw_data, cmd);
  vkw::CmdEndRendering(device, cmd);
}

}  // namespace vkr
