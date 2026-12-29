#pragma once

#include <cstdint>
#include <optional>

#include "vkw/Allocator.hpp"
#include "vkw/Device.hpp"
#include "vkw/Swapchain.hpp"

#include <volk.h>

namespace vkr {

// One-shot swapchain readback to PPM for the UI/CLI screenshot button. The
// caller inserts the color->transfer barrier before RecordCopy and the
// present transition after it.
class Capture final {
 public:
  void RecordCopy(VkCommandBuffer cmd, const vkw::Device &device, const vkw::Swapchain &swapchain,
                  vkw::Allocator &allocator, std::optional<vkw::Buffer> &out_buffer) const;
  void Finish(const vkw::Device &device, const vkw::Swapchain &swapchain,
              std::optional<vkw::Buffer> &buffer);

 private:
  std::uint32_t sequence_ = 0;
};

}  // namespace vkr
