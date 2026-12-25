#include "render/passes/CullPass.hpp"

#include <array>
#include <cstddef>
#include <span>

#include "core/Log.hpp"
#include "cull_frustum_comp_spv.h"
#include "cull_occlusion_comp_spv.h"
#include "cull_previous_comp_spv.h"
#include "vkw/Commands.hpp"

namespace vkr {
namespace {

struct CullPush {
  std::uint64_t items_address = 0;
  std::uint64_t args_address = 0;
  std::uint64_t counts_address = 0;
  std::uint32_t item_count = 0;
  std::uint32_t capacity = 0;
  std::uint32_t transparent_count = 0;
  std::uint32_t hiz_mips = 0;
  std::uint32_t shadow_enabled = 0;
  std::uint32_t pad = 0;
  std::uint64_t prev_visibility_address = 0;
  std::uint64_t current_visibility_address = 0;
};

static_assert(sizeof(CullPush) == 64);
static_assert(offsetof(CullPush, items_address) == 0);
static_assert(offsetof(CullPush, args_address) == 8);
static_assert(offsetof(CullPush, counts_address) == 16);
static_assert(offsetof(CullPush, item_count) == 24);
static_assert(offsetof(CullPush, capacity) == 28);
static_assert(offsetof(CullPush, transparent_count) == 32);
static_assert(offsetof(CullPush, hiz_mips) == 36);
static_assert(offsetof(CullPush, shadow_enabled) == 40);
static_assert(offsetof(CullPush, prev_visibility_address) == 48);
static_assert(offsetof(CullPush, current_visibility_address) == 56);

constexpr std::uint32_t kCullGroupSize = 64;

void ClearCountBuffer(VkCommandBuffer cmd, const vkw::Device &device, const vkw::Buffer &counts) {
  device->vkCmdFillBuffer(cmd, counts.Handle(), 0, VK_WHOLE_SIZE, 0);
  vkw::CmdBufferBarrier(device, cmd, counts.Handle(), vkw::stage::kTransfer,
                        vkw::access::kTransferWrite, vkw::stage::kComputeShader,
                        vkw::access::kShaderStorageRead | vkw::access::kShaderStorageWrite);
}

void FinishCountAndArgsBarriers(VkCommandBuffer cmd, const vkw::Device &device,
                                const vkw::Buffer &args, const vkw::Buffer &counts,
                                bool dispatched) {
  const vkw::Buffer *args_buffer = dispatched ? &args : nullptr;
  if (args_buffer != nullptr) {
    vkw::CmdBufferBarrier(device, cmd, args_buffer->Handle(), vkw::stage::kComputeShader,
                          vkw::access::kShaderStorageWrite, vkw::stage::kDrawIndirect,
                          vkw::access::kIndirectCommandRead);
    vkw::CmdBufferBarrier(device, cmd, counts.Handle(),
                          vkw::stage::kComputeShader | vkw::stage::kTransfer,
                          vkw::access::kShaderStorageWrite | vkw::access::kTransferWrite,
                          vkw::stage::kDrawIndirect | vkw::stage::kTransfer,
                          vkw::access::kIndirectCommandRead | vkw::access::kTransferRead);
  } else {
    vkw::CmdBufferBarrier(device, cmd, counts.Handle(), vkw::stage::kTransfer,
                          vkw::access::kTransferWrite,
                          vkw::stage::kDrawIndirect | vkw::stage::kTransfer,
                          vkw::access::kIndirectCommandRead | vkw::access::kTransferRead);
  }
}

void CopyStats(VkCommandBuffer cmd, const vkw::Device &device, const FrameResources &resources,
               std::uint32_t slot, const vkw::Buffer &counts, bool copy_stats) {
  if (!copy_stats) {
    return;
  }
  vkw::CmdCopyBuffer(device, cmd, counts.Handle(), resources.StatsBuffer(slot).Handle(),
                     counts.Size());
  // The timeline wait only orders the copy against the host later; make the
  // transfer write visible to host reads as well.
  vkw::CmdBufferBarrier(device, cmd, resources.StatsBuffer(slot).Handle(), vkw::stage::kTransfer,
                        vkw::access::kTransferWrite, vkw::stage::kHost, vkw::access::kHostRead);
}

}  // namespace

auto CullPass::Init(const vkw::Device &device, const PassLayouts &layouts) -> bool {
  Shutdown();
  const std::array<VkDescriptorSetLayout, 2> set_layouts = {layouts.FrameLayout().Handle(),
                                                            layouts.PassLayout().Handle()};
  if (layout_.Init(device, set_layouts, VK_SHADER_STAGE_COMPUTE_BIT, 64) != VK_SUCCESS) {
    vkr::log::Error("failed to create GPU culling pipeline layout");
    Shutdown();
    return false;
  }
  if (frustum_pipeline_.Init(device, layout_.Handle(), std::span(cull_frustum_comp_spv))
          != VK_SUCCESS
      || occlusion_pipeline_.Init(device, layout_.Handle(), std::span(cull_occlusion_comp_spv))
             != VK_SUCCESS
      || previous_pipeline_.Init(device, layout_.Handle(), std::span(cull_previous_comp_spv))
             != VK_SUCCESS) {
    vkr::log::Error("failed to create GPU culling compute pipelines");
    Shutdown();
    return false;
  }
  return true;
}

void CullPass::Shutdown() {
  previous_pipeline_.Reset();
  occlusion_pipeline_.Reset();
  frustum_pipeline_.Reset();
  layout_.Reset();
}

void CullPass::RecordFrustum(VkCommandBuffer cmd, const vkw::Device &device,
                             const FrameResources &resources, std::uint32_t slot,
                             const RenderScene &render_scene, const DrawList &draw_list,
                             const RenderSettings &settings, bool copy_stats) {
  const auto &args = resources.ArgBuffer(slot, FrameResources::IndirectSet::kCull);
  const auto &counts = resources.CountBuffer(slot, FrameResources::IndirectSet::kCull);
  ClearCountBuffer(cmd, device, counts);

  const std::uint32_t item_count = draw_list.ItemCount();
  const bool dispatched = item_count > 0 && static_cast<bool>(frustum_pipeline_);
  if (dispatched) {
    const CullPush push{
        .items_address = render_scene.CullItemAddress(slot),
        .args_address = resources.ArgAddress(slot, FrameResources::IndirectSet::kCull),
        .counts_address = resources.CountAddress(slot, FrameResources::IndirectSet::kCull),
        .item_count = item_count,
        .capacity = resources.Capacity(),
        .transparent_count = draw_list.TransparentCount(),
        .hiz_mips = 0,
        .shadow_enabled = settings.shadow_enabled ? 1U : 0U,
    };
    vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE, frustum_pipeline_.Handle());
    vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                              frustum_pipeline_.Layout(), 0, resources.FrameSet(slot));
    vkw::CmdPushConstants(device, cmd, frustum_pipeline_.Layout(), VK_SHADER_STAGE_COMPUTE_BIT,
                          push);
    vkw::CmdDispatch(device, cmd, (item_count + kCullGroupSize - 1U) / kCullGroupSize);
  }
  FinishCountAndArgsBarriers(cmd, device, args, counts, dispatched);
  CopyStats(cmd, device, resources, slot, counts, copy_stats);
}

void CullPass::RecordPrevious(VkCommandBuffer cmd, const vkw::Device &device,
                              const FrameResources &resources, std::uint32_t slot,
                              const RenderScene &render_scene, const DrawList &draw_list,
                              std::uint64_t prev_visibility_address) {
  const auto &args = resources.ArgBuffer(slot, FrameResources::IndirectSet::kPrevious);
  const auto &counts = resources.CountBuffer(slot, FrameResources::IndirectSet::kPrevious);
  ClearCountBuffer(cmd, device, counts);
  for (std::uint32_t index = 0; index < RenderScene::kVisibilityBufferCount; ++index) {
    const vkw::Buffer &visibility = render_scene.VisibilityBuffer(index);
    if (visibility) {
      vkw::CmdBufferBarrier(device, cmd, visibility.Handle(), vkw::stage::kComputeShader,
                            vkw::access::kShaderStorageRead | vkw::access::kShaderStorageWrite,
                            vkw::stage::kComputeShader,
                            vkw::access::kShaderStorageRead | vkw::access::kShaderStorageWrite);
    }
  }

  const std::uint32_t item_count = draw_list.ItemCount();
  const bool dispatched = item_count > 0 && static_cast<bool>(previous_pipeline_);
  if (dispatched) {
    const CullPush push{
        .items_address = render_scene.CullItemAddress(slot),
        .args_address = resources.ArgAddress(slot, FrameResources::IndirectSet::kPrevious),
        .counts_address = resources.CountAddress(slot, FrameResources::IndirectSet::kPrevious),
        .item_count = item_count,
        .capacity = resources.Capacity(),
        .transparent_count = 0,
        .hiz_mips = 0,
        .shadow_enabled = 0,
        .prev_visibility_address = prev_visibility_address,
        .current_visibility_address = 0,
    };
    vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE, previous_pipeline_.Handle());
    vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                              previous_pipeline_.Layout(), 0, resources.FrameSet(slot));
    vkw::CmdPushConstants(device, cmd, previous_pipeline_.Layout(), VK_SHADER_STAGE_COMPUTE_BIT,
                          push);
    vkw::CmdDispatch(device, cmd, (item_count + kCullGroupSize - 1U) / kCullGroupSize);
  }
  FinishCountAndArgsBarriers(cmd, device, args, counts, dispatched);
}

void CullPass::RecordOcclusion(VkCommandBuffer cmd, const vkw::Device &device,
                               const FrameResources &resources, std::uint32_t slot,
                               const RenderScene &render_scene, const DrawList &draw_list,
                               VkImageView hiz_view, VkSampler hiz_sampler, std::uint32_t hiz_mips,
                               std::uint64_t prev_visibility_address,
                               std::uint64_t current_visibility_address, bool copy_stats) {
  const auto &args = resources.ArgBuffer(slot, FrameResources::IndirectSet::kOcclusion);
  const auto &counts = resources.CountBuffer(slot, FrameResources::IndirectSet::kOcclusion);
  ClearCountBuffer(cmd, device, counts);

  const std::uint32_t item_count = draw_list.ItemCount();
  const bool dispatched = item_count > 0 && static_cast<bool>(occlusion_pipeline_)
                          && hiz_view != VK_NULL_HANDLE && hiz_sampler != VK_NULL_HANDLE;
  if (dispatched) {
    const VkDescriptorImageInfo hiz_info{
        .sampler = hiz_sampler,
        .imageView = hiz_view,
        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
    };
    const VkWriteDescriptorSet hiz_write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstBinding = 8,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &hiz_info,
    };
    const CullPush push{
        .items_address = render_scene.CullItemAddress(slot),
        .args_address = resources.ArgAddress(slot, FrameResources::IndirectSet::kOcclusion),
        .counts_address = resources.CountAddress(slot, FrameResources::IndirectSet::kOcclusion),
        .item_count = item_count,
        .capacity = resources.Capacity(),
        .transparent_count = draw_list.TransparentCount(),
        .hiz_mips = hiz_mips,
        .shadow_enabled = 0,
        .prev_visibility_address = prev_visibility_address,
        .current_visibility_address = current_visibility_address,
    };
    vkw::CmdBindPipeline(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE, occlusion_pipeline_.Handle());
    vkw::CmdBindDescriptorSet(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                              occlusion_pipeline_.Layout(), 0, resources.FrameSet(slot));
    vkw::CmdPushDescriptors(device, cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            occlusion_pipeline_.Layout(), 1, std::span(&hiz_write, 1));
    vkw::CmdPushConstants(device, cmd, occlusion_pipeline_.Layout(), VK_SHADER_STAGE_COMPUTE_BIT,
                          push);
    vkw::CmdDispatch(device, cmd, (item_count + kCullGroupSize - 1U) / kCullGroupSize);
  }
  FinishCountAndArgsBarriers(cmd, device, args, counts, dispatched);
  CopyStats(cmd, device, resources, slot, counts, copy_stats);
}

}  // namespace vkr
