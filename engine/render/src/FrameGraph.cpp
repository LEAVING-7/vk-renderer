#include "render/FrameGraph.hpp"

#include <vector>

#include "vkw/Commands.hpp"

namespace vkr {
namespace {

constexpr VkAccessFlags2 kWriteAccessMask =
    VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT
    | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
    | VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_HOST_WRITE_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;

auto IsWriteAccess(VkAccessFlags2 access) -> bool { return (access & kWriteAccessMask) != 0; }

}  // namespace

void FrameGraph::Reset() { resources_.clear(); }

auto FrameGraph::RegisterImage(std::string_view name, VkImage image, VkImageAspectFlags aspect,
                               VkImageLayout layout) -> ResourceId {
  ResourceState state;
  state.is_image = true;
  state.name = std::string(name);
  state.image = image;
  state.aspect = aspect;
  state.layout = layout;
  resources_.push_back(std::move(state));
  return static_cast<ResourceId>(resources_.size() - 1);
}

auto FrameGraph::RegisterBuffer(std::string_view name, VkBuffer buffer) -> ResourceId {
  ResourceState state;
  state.is_image = false;
  state.name = std::string(name);
  state.buffer = buffer;
  resources_.push_back(std::move(state));
  return static_cast<ResourceId>(resources_.size() - 1);
}

void FrameGraph::SetImage(ResourceId id, VkImage image, VkImageAspectFlags aspect,
                          VkImageLayout layout) {
  if (id >= resources_.size() || !resources_[id].is_image) {
    return;
  }
  ResourceState &state = resources_[id];
  state.image = image;
  state.aspect = aspect;
  state.layout = layout;
  state.write_stage = 0;
  state.write_access = 0;
  state.read_stage = 0;
  state.read_access = 0;
  state.synced_read_stage = 0;
  state.synced_read_access = 0;
  state.has_write = false;
  state.valid = false;
}

void FrameGraph::SetBuffer(ResourceId id, VkBuffer buffer) {
  if (id >= resources_.size() || resources_[id].is_image) {
    return;
  }
  ResourceState &state = resources_[id];
  state.buffer = buffer;
  state.write_stage = 0;
  state.write_access = 0;
  state.read_stage = 0;
  state.read_access = 0;
  state.synced_read_stage = 0;
  state.synced_read_access = 0;
  state.has_write = false;
  state.valid = false;
}

void FrameGraph::Execute(VkCommandBuffer cmd, const vkw::Device &device,
                         std::span<const Pass> passes) {
  std::vector<VkImageMemoryBarrier2> image_barriers;
  std::vector<VkBufferMemoryBarrier2> buffer_barriers;

  for (const Pass &pass : passes) {
    image_barriers.clear();
    buffer_barriers.clear();
    for (const ResourceUse &use : pass.uses) {
      if (use.resource >= resources_.size()) {
        continue;
      }
      ResourceState &state = resources_[use.resource];
      const bool current_write = IsWriteAccess(use.access);
      const bool has_handle =
          state.is_image ? state.image != VK_NULL_HANDLE : state.buffer != VK_NULL_HANDLE;
      if (!has_handle) {
        continue;
      }
      const bool layout_change = state.is_image && state.valid && state.layout != use.layout;
      bool need_barrier = false;
      VkPipelineStageFlags2 src_stage = 0;
      VkAccessFlags2 src_access = 0;

      if (state.valid) {
        if (current_write && (state.has_write || state.read_stage != 0)) {
          need_barrier = true;
          src_stage = state.write_stage | state.read_stage;
          src_access = state.write_access | state.read_access;
        } else if (!current_write && state.has_write
                   && ((use.stage & ~state.synced_read_stage) != 0
                       || (use.access & ~state.synced_read_access) != 0)) {
          need_barrier = true;
          src_stage = state.write_stage;
          src_access = state.write_access;
        }
      }
      if (layout_change) {
        need_barrier = true;
        if (src_stage == 0) {
          src_stage = state.write_stage | state.read_stage;
        }
        if (src_access == 0) {
          src_access = state.write_access | state.read_access;
        }
      }
      if (need_barrier) {
        if (src_stage == 0) {
          src_stage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
        }
        if (state.is_image) {
          image_barriers.push_back(VkImageMemoryBarrier2{
              .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
              .srcStageMask = src_stage,
              .srcAccessMask = src_access,
              .dstStageMask = use.stage,
              .dstAccessMask = use.access,
              .oldLayout = state.layout,
              .newLayout = use.layout,
              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
              .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
              .image = state.image,
              .subresourceRange =
                  {
                      .aspectMask = state.aspect,
                      .baseMipLevel = 0,
                      .levelCount = VK_REMAINING_MIP_LEVELS,
                      .baseArrayLayer = 0,
                      .layerCount = VK_REMAINING_ARRAY_LAYERS,
                  },
          });
        } else {
          buffer_barriers.push_back(VkBufferMemoryBarrier2{
              .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
              .srcStageMask = src_stage,
              .srcAccessMask = src_access,
              .dstStageMask = use.stage,
              .dstAccessMask = use.access,
              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
              .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
              .buffer = state.buffer,
              .offset = 0,
              .size = VK_WHOLE_SIZE,
          });
        }
      }

      state.valid = true;
      if (state.is_image) {
        state.layout = use.layout;
      }
      if (current_write) {
        state.has_write = true;
        state.write_stage = use.stage;
        state.write_access = use.access;
        state.read_stage = 0;
        state.read_access = 0;
        state.synced_read_stage = 0;
        state.synced_read_access = 0;
      } else {
        state.read_stage |= use.stage;
        state.read_access |= use.access;
        if (state.has_write) {
          state.synced_read_stage |= use.stage;
          state.synced_read_access |= use.access;
        }
      }
    }
    if (!image_barriers.empty() || !buffer_barriers.empty()) {
      vkw::CmdPipelineBarrier2(device, cmd, {},
                               std::span<const VkBufferMemoryBarrier2>(buffer_barriers),
                               std::span<const VkImageMemoryBarrier2>(image_barriers));
    }
    if (pass.record) {
      pass.record(cmd);
    }
  }
}

}  // namespace vkr
