#pragma once

#include <cstdint>

#include "core/AppState.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "vkw/Device.hpp"
#include "vkw/Pipeline.hpp"

#include <volk.h>

namespace vkr {

// GPU culling compute passes.
//  - Frustum cull: sphere vs camera + three shadow cascade frusta, compacts
//    indirect commands per state category and shadow cascade, and keeps the
//    transparent category in its CPU-sorted order.
//  - Occlusion cull: repeats the camera frustum test and adds a conservative
//    sphere-vs-Hi-Z max-depth test against the depth prepass pyramid, writing
//    the final compacted indirect commands for the GBuffer/transparent passes.
// Both passes write atomic draw counts plus visible draw/triangle stats into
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
                     const FrameResources &resources, std::uint32_t slot, const DrawList &draw_list,
                     const RenderSettings &settings, bool copy_stats);

  void RecordOcclusion(VkCommandBuffer cmd, const vkw::Device &device,
                       const FrameResources &resources, std::uint32_t slot,
                       const DrawList &draw_list, VkImageView hiz_view, VkSampler hiz_sampler,
                       std::uint32_t hiz_mips, bool copy_stats);

 private:
  vkw::PipelineLayout layout_;
  vkw::ComputePipeline frustum_pipeline_;
  vkw::ComputePipeline occlusion_pipeline_;
};

}  // namespace vkr
