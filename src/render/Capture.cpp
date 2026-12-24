#include "render/Capture.hpp"

#include <cstdio>
#include <string>
#include <vector>

#include "core/GpuCommon.hpp"
#include "core/Log.hpp"
#include "vkw/Commands.hpp"

namespace vkr {

void Capture::RecordCopy(VkCommandBuffer cmd, const vkw::Device &device,
                         const vkw::Swapchain &swapchain, vkw::Allocator &allocator,
                         std::optional<vkw::Buffer> &out_buffer) const {
  const VkFormat format = swapchain.Format();
  const bool bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;
  const bool rgba = format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_R8G8B8A8_UNORM;
  if (!bgra && !rgba) {
    return;
  }
  const VkDeviceSize capture_bytes =
      static_cast<VkDeviceSize>(swapchain.Extent().width) * swapchain.Extent().height * 4U;
  out_buffer =
      allocator.CreateBuffer(HostBufferDesc(capture_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT));
  if (out_buffer && *out_buffer) {
    const VkBufferImageCopy region{
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageOffset = {0, 0, 0},
        .imageExtent = {swapchain.Extent().width, swapchain.Extent().height, 1},
    };
    vkw::CmdCopyImageToBuffer(device, cmd, swapchain.Image(), VK_IMAGE_LAYOUT_GENERAL,
                              out_buffer->Handle(), region);
  }
}

void Capture::Finish(const vkw::Device &device, const vkw::Swapchain &swapchain,
                     std::optional<vkw::Buffer> &buffer) {
  if (!buffer.has_value()) {
    return;
  }
  device->vkDeviceWaitIdle(device.Handle());
  const VkFormat format = swapchain.Format();
  const bool bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;
  if (buffer->Mapped() != nullptr) {
    const std::uint32_t width = swapchain.Extent().width;
    const std::uint32_t height = swapchain.Extent().height;
    const auto *pixels = static_cast<const std::uint8_t *>(buffer->Mapped());
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3U);
    for (std::uint32_t i = 0; i < width * height; ++i) {
      const std::uint8_t *pixel = pixels + static_cast<std::size_t>(i) * 4U;
      std::uint8_t *out = &rgb[static_cast<std::size_t>(i) * 3U];
      out[0] = bgra ? pixel[2] : pixel[0];
      out[1] = pixel[1];
      out[2] = bgra ? pixel[0] : pixel[2];
    }
    const std::string file_name = "screenshot_ui_" + std::to_string(sequence_++) + ".ppm";
    if (std::FILE *file = std::fopen(file_name.c_str(), "wb")) {
      std::fprintf(file, "P6\n%u %u\n255\n", width, height);
      std::fwrite(rgb.data(), 1, rgb.size(), file);
      std::fclose(file);
      std::printf("saved UI screenshot %s (%ux%u)\n", file_name.c_str(), width, height);
    } else {
      vkr::log::Error("failed to write screenshot '{}'", file_name);
    }
  }
  buffer.reset();
}

}  // namespace vkr
