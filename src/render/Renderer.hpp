#pragma once

#include <cstdint>

#include "core/AppState.hpp"
#include "gpu/FrameLoop.hpp"
#include "gpu/GpuContext.hpp"
#include "gpu/GpuProfiler.hpp"
#include "render/Capture.hpp"
#include "render/DrawList.hpp"
#include "render/FrameResources.hpp"
#include "render/PassLayouts.hpp"
#include "render/RenderScene.hpp"
#include "render/RenderTargets.hpp"
#include "render/ShadowCascades.hpp"
#include "render/passes/AoPass.hpp"
#include "render/passes/CullPass.hpp"
#include "render/passes/GBufferPass.hpp"
#include "render/passes/HiZPass.hpp"
#include "render/passes/LightingPass.hpp"
#include "render/passes/ShadowPass.hpp"
#include "render/passes/TonemapPass.hpp"
#include "render/passes/TransparentPass.hpp"
#include "render/passes/UiPass.hpp"
#include "scene/Scene.hpp"

#include <volk.h>

#include <glm/glm.hpp>

struct ImDrawData;

namespace vkr {

struct FrameInput {
  VkExtent2D extent{};
  glm::mat4 view{1.0F};
  glm::mat4 projection{1.0F};
  glm::vec3 eye{0.0F};
  float near_plane = 0.05F;
  float far_plane = 500.0F;
  double time_seconds = 0.0;
  const LightingState *lighting = nullptr;
  RenderSettings *settings = nullptr;
  std::int32_t selected_node = -1;
  ImDrawData *ui_draw_data = nullptr;
};

// Orchestrates the frame: swapchain acquisition, cascades, draw list upload,
// pass recording with explicit inter-pass / inter-frame barriers, submit and
// present. It is input-agnostic (Application routes events/UI/camera).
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

  auto Init(Scene &scene, RenderScene &render_scene, VkExtent2D initial_extent, bool vsync) -> bool;
  auto SetScene(Scene &scene, RenderScene &render_scene) -> bool;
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
                            const ShadowCascades &cascades, const FrameData &frame_data) -> bool;
  auto EnsureDrawBuffers(Scene &scene, RenderScene &render_scene) -> bool;
  void RecordInterFrameBarriers(VkCommandBuffer cmd) const;
  void RecordGBufferToLightingBarriers(VkCommandBuffer cmd) const;
  void RecordOcclusionPhase2Barriers(VkCommandBuffer cmd) const;
  void RecordLightingToTransparentBarriers(VkCommandBuffer cmd) const;
  void RecordTransparentToTonemapBarriers(VkCommandBuffer cmd) const;

  GpuContext &context_;
  vkw::Device &device_;
  vkw::Allocator &allocator_;
  vkw::Uploader &uploader_;
  Scene *scene_ = nullptr;
  RenderScene *render_scene_ = nullptr;

  FrameLoop frame_loop_;
  PassLayouts layouts_;
  RenderTargets targets_;
  CullPass cull_pass_;
  ShadowPass shadow_pass_;
  HiZPass hiz_pass_;
  GBufferPass gbuffer_pass_;
  AoPass ao_pass_;
  LightingPass lighting_pass_;
  TransparentPass transparent_pass_;
  TonemapPass tonemap_pass_;
  UiPass ui_pass_;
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
  bool initialized_ = false;
};

}  // namespace vkr
