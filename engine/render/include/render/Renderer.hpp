#pragma once

#include <cstdint>
#include <span>

#include "gpu/FrameLoop.hpp"
#include "gpu/GpuContext.hpp"
#include "gpu/GpuProfiler.hpp"
#include "render/Capture.hpp"
#include "render/DrawList.hpp"
#include "render/FrameGraph.hpp"
#include "render/FrameResources.hpp"
#include "render/Overlay.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderTargets.hpp"
#include "render/RenderTypes.hpp"
#include "render/RenderWorld.hpp"
#include "render/ShadowCascades.hpp"
#include "render/passes/AoPass.hpp"
#include "render/passes/BloomPass.hpp"
#include "render/passes/CullPass.hpp"
#include "render/passes/GBufferPass.hpp"
#include "render/passes/HiZPass.hpp"
#include "render/passes/LightClusterPass.hpp"
#include "render/passes/LightingPass.hpp"
#include "render/passes/ShadowPass.hpp"
#include "render/passes/SkyPass.hpp"
#include "render/passes/TaaPass.hpp"
#include "render/passes/TonemapPass.hpp"
#include "render/passes/TransparentPass.hpp"

#include <volk.h>

#include <glm/glm.hpp>

namespace vkr {

// Per-frame render request. The renderer only sees RenderWorld, a RenderView
// snapshot, generic overlay/outline lists and render settings; it has no
// knowledge of ECS entities, asset loading, SDL or the editor.
struct FrameInput {
  RenderView view{};
  VkExtent2D extent{};
  double time_seconds = 0.0;
  RenderSettings *settings = nullptr;
  RenderOverlay *overlay = nullptr;
  std::span<const InstanceHandle> outlines{};
};

// Orchestrates the frame: swapchain acquisition, cascades, draw list upload,
// pass recording with explicit inter-pass / inter-frame barriers, submit and
// present.
class Renderer final {
 public:
  enum class Result {
    kPresented,
    kSkipped,
    kFailure,
  };

  explicit Renderer(GpuContext &context);
  Renderer(const Renderer &) = delete;
  auto operator=(const Renderer &) -> Renderer & = delete;
  ~Renderer();

  auto Init(RenderWorld &world, VkExtent2D initial_extent, bool vsync) -> bool;
  auto Render(FrameInput &input) -> Result;
  void Shutdown();

  [[nodiscard]]
  auto ColorFormat() const -> VkFormat {
    return frame_loop_.Format();
  }

  [[nodiscard]]
  auto ColorImageCount() const -> std::uint32_t {
    return frame_loop_.ImageCount();
  }

  [[nodiscard]]
  auto FramesPresented() const -> std::uint64_t {
    return frames_presented_;
  }

  [[nodiscard]]
  auto WireframeAvailable() const -> bool {
    return gbuffer_pass_.WireframeAvailable();
  }

  [[nodiscard]]
  auto PassTimingsNow() const -> const PassTimings & {
    return pass_timings_;
  }

  [[nodiscard]]
  auto StatsNow() const -> FrameStats {
    return FrameStats{
        .frame_ms = frame_ms_ema_,
        .last_frame_ms = last_frame_ms_,
        .frames_presented = frames_presented_,
        .draw_calls = last_draw_calls_,
        .triangles = last_triangles_,
    };
  }

  // Runs deferred deletions whose timeline value has completed.
  void CollectGarbage();

  [[nodiscard]]
  auto LastSubmittedValue() const -> std::uint64_t {
    return frame_loop_.LastSubmittedValue();
  }

 private:
  auto PrepareFrameUniforms(std::uint32_t slot, const FrameInput &input,
                            const glm::mat4 &render_view_proj, const ShadowCascades &cascades,
                            const FrameData &frame_data) -> bool;
  auto EnsureDrawBuffers(std::uint32_t object_capacity, std::uint32_t arg_capacity,
                         std::uint32_t count_capacity, std::uint32_t bucket_capacity) -> bool;
  void UpdateGraphTargetResources();

  enum GraphResource : std::uint32_t {
    kGraphDepth = 0,
    kGraphGBuffer0,
    kGraphGBuffer1,
    kGraphGBuffer2,
    kGraphGBuffer3,
    kGraphHdr,
    kGraphAo,
    kGraphShadow,
    kGraphBloom0,
    kGraphBloom1,
    kGraphBloom2,
    kGraphBloom3,
    kGraphBloom4,
    kGraphTaa0,
    kGraphTaa1,
    kGraphHiZ,
    kGraphResourceCount,
  };

  FrameGraph frame_graph_;
  std::array<FrameGraph::ResourceId, kGraphResourceCount> graph_resources_{};

  GpuContext &context_;
  vkw::Device &device_;
  vkw::Allocator &allocator_;
  vkw::Uploader &uploader_;
  RenderWorld *world_ = nullptr;

  FrameLoop frame_loop_;
  PassLayouts layouts_;
  RenderTargets targets_;
  CullPass cull_pass_;
  ShadowPass shadow_pass_;
  HiZPass hiz_pass_;
  LightClusterPass light_cluster_pass_;
  GBufferPass gbuffer_pass_;
  AoPass ao_pass_;
  LightingPass lighting_pass_;
  SkyPass sky_pass_;
  TransparentPass transparent_pass_;
  BloomPass bloom_pass_;
  TaaPass taa_pass_;
  TonemapPass tonemap_pass_;
  vkw::Sampler post_sampler_;
  FrameResources frame_resources_;
  GpuProfiler profiler_;
  DrawList draw_list_;
  Capture capture_;

  std::array<VkFormat, 4> gbuffer_formats_{};
  std::uint64_t frames_presented_ = 0;
  double frame_ms_ema_ = 0.0;
  float last_frame_ms_ = 0.0F;
  std::uint32_t last_draw_calls_ = 0;
  std::uint32_t last_triangles_ = 0;
  PassTimings pass_timings_{};
  std::uint32_t visibility_parity_ = 0;
  // TAA temporal state: previous jittered view-projection, ping-pong history
  // index (last frame's resolved target), and Halton sample counter.
  glm::mat4 prev_taa_view_proj_{1.0F};
  std::uint32_t taa_history_index_ = 0;
  std::uint32_t taa_sample_index_ = 0;
  bool taa_history_valid_ = false;
  bool initialized_ = false;
};

}  // namespace vkr
