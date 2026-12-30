#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "vkw/Device.hpp"

#include <volk.h>

namespace vkr {

// Small execution-time frame graph: passes declare the image resources they
// read/write with stage/access/layout, and the graph derives per-resource
// barriers from the previous use (including across frames). Pass recording
// stays opaque (each pass owns its dynamic rendering scope). Buffers accessed
// through descriptors or push constants can be declared too; BDA buffer uses
// inside a dedicated pass remain the pass's responsibility unless declared.
class FrameGraph final {
 public:
  using ResourceId = std::uint32_t;
  static constexpr ResourceId kInvalidResource = 0xFFFFFFFFu;

  struct ResourceUse {
    ResourceId resource = kInvalidResource;
    VkPipelineStageFlags2 stage = 0;
    VkAccessFlags2 access = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL;
  };

  struct Pass {
    std::string_view name;
    std::vector<ResourceUse> uses;
    std::function<void(VkCommandBuffer)> record;
  };

  FrameGraph() = default;
  FrameGraph(const FrameGraph &) = delete;
  auto operator=(const FrameGraph &) -> FrameGraph & = delete;
  ~FrameGraph() = default;

  void Reset();

  auto RegisterImage(std::string_view name, VkImage image, VkImageAspectFlags aspect,
                     VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL) -> ResourceId;
  auto RegisterBuffer(std::string_view name, VkBuffer buffer) -> ResourceId;

  // Updates a resource handle after reallocating targets (resize). The new
  // image is assumed to already be in `layout`; its dependency state resets so
  // the first use starts from a clean slate.
  void SetImage(ResourceId id, VkImage image, VkImageAspectFlags aspect,
                VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL);
  void SetBuffer(ResourceId id, VkBuffer buffer);

  // Executes passes in order, emitting barriers before each pass from declared
  // resource uses. Resource states persist across calls (inter-frame hazards).
  void Execute(VkCommandBuffer cmd, const vkw::Device &device, std::span<const Pass> passes);

 private:
  struct ResourceState {
    bool is_image = false;
    std::string name;
    VkImage image = VK_NULL_HANDLE;
    VkImageAspectFlags aspect = 0;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL;
    VkPipelineStageFlags2 write_stage = 0;
    VkAccessFlags2 write_access = 0;
    VkPipelineStageFlags2 read_stage = 0;
    VkAccessFlags2 read_access = 0;
    VkPipelineStageFlags2 synced_read_stage = 0;
    VkAccessFlags2 synced_read_access = 0;
    bool has_write = false;
    bool valid = false;
  };

  std::vector<ResourceState> resources_;
};

}  // namespace vkr
