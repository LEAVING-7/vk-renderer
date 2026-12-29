#pragma once

#include <cstdint>

#include "render/RenderTypes.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderWorld.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

#include <volk.h>

namespace vkr {

// GPU culling compute passes.
//  - Frustum cull: sphere vs camera + three shadow cascade frusta, compacts
//    indirect commands per state category and per shadow cascade, and keeps
//    the transparent category in its CPU-sorted order.
//  - Previous-visible prep: emits the phase-1 draw list for objects that were
//    visible in the previous frame (temporal occlusion culling).
//  - Occlusion cull: tests all camera-frustum objects against the Hi-Z pyramid
//    built from phase-1 depth, records this frame's visibility per stable
//    object ID, and emits phase-2 draws for newly visible objects.
// All passes write atomic draw counts plus visible draw/triangle stats into
// the frame slot's indirect count buffers.
class CullPass final {
 public:
  CullPass() = default;
  CullPass(const CullPass &) = delete;
  auto operator=(const CullPass &) -> CullPass & = delete;
  ~CullPass() = default;

  auto Init(const vkw::Device &device, const PassLayouts &layouts) -> bool;
  void Shutdown();

  void RecordFrustum(VkCommandBuffer cmd, const vkw::Device &device,
                     const FrameResources &resources, std::uint32_t slot,
                     const RenderWorld &render_world, const DrawList &draw_list,
                     const RenderSettings &settings, bool copy_stats);

  void RecordPrevious(VkCommandBuffer cmd, const vkw::Device &device,
                      const FrameResources &resources, std::uint32_t slot,
                      const RenderWorld &render_world, const DrawList &draw_list,
                      std::uint64_t prev_visibility_address);

  void RecordOcclusion(VkCommandBuffer cmd, const vkw::Device &device,
                       const FrameResources &resources, std::uint32_t slot,
                       const RenderWorld &render_world, const DrawList &draw_list,
                       VkImageView hiz_view, VkSampler hiz_sampler, std::uint32_t hiz_mips,
                       std::uint64_t prev_visibility_address,
                       std::uint64_t current_visibility_address, bool copy_stats);

 private:
  vkw::PipelineLayout layout_;
  vkw::ComputePipeline frustum_pipeline_;
  vkw::ComputePipeline occlusion_pipeline_;
  vkw::ComputePipeline previous_pipeline_;
};

}  // namespace vkr
