#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "animation/AnimationPlayer.hpp"
#include "camera/CameraController.hpp"
#include "core/GpuCommon.hpp"
#include "platform/Screenshot.hpp"
#include "render/BindlessResources.hpp"
#include "render/PipelineSet.hpp"
#include "render/ShaderLayout.hpp"
#include "scene/GltfLoader.hpp"
#include "scene/SceneGpu.hpp"
#include "ui/DebugUi.hpp"
#include "vkw/Allocator.hpp"
#include "vkw/Commands.hpp"
#include "vkw/Descriptors.hpp"
#include "vkw/Device.hpp"
#include "vkw/FrameSync.hpp"
#include "vkw/Instance.hpp"
#include "vkw/Pipeline.hpp"
#include "vkw/Swapchain.hpp"

#include <glm/glm.hpp>

struct SDL_Window;
union SDL_Event;

namespace vkr {

// Vulkan glTF renderer application: SDL window + swapchain, deferred scene
// shading (opaque geometry writes a GBuffer, a fullscreen lighting pass
// accumulates linear HDR, transparent geometry shades forward into the same
// HDR target, and a tonemap pass presents it). Descriptor sets follow the
// project-wide layout: 0 frame, 1 pass, 2 bindless, 3 materials (see
// ShaderLayout.hpp). The Dear ImGui debug overlay is a separate component
// (DebugUi); this class only forwards events to it, hands it per-frame
// state, and submits its draw data. Camera, animation, pipeline, bindless
// registry and scene-GPU state live in their own components
// (CameraController, AnimationPlayer, PipelineSet, BindlessResources,
// SceneGpu). The SDL_MAIN_USE_CALLBACKS entry point lives in SdlMain.cpp and
// forwards to this class; examples link the same library and preset a
// default model path through the constructor.
class Renderer final {
 public:
  enum class Result {
    kContinue,
    kSuccess,
    kFailure,
  };

  // `default_model_path` is used when no --model argument is given (examples
  // preset the vintage-car scene through it).
  explicit Renderer(std::string default_model_path = {});
  Renderer(const Renderer &) = delete;
  auto operator=(const Renderer &) -> Renderer & = delete;
  ~Renderer();

  auto Init(int argc, char **argv) -> Result;
  auto Iterate() -> Result;
  auto HandleEvent(const SDL_Event &event) -> Result;
  void Shutdown(bool success);

  [[nodiscard]]
  auto FramesPresented() const -> std::uint64_t {
    return frames_presented_;
  }

 private:
  void ParseArgs(int argc, char **argv);
  auto EnsureFrameResources(std::uint32_t count) -> bool;
  auto CreateGraphicsResources(VkExtent2D extent) -> bool;
  auto RecreateSwapchain(VkExtent2D extent) -> bool;
  // (Re)creates the depth attachment, the GBuffer attachments and the HDR
  // target at `extent` (all parked in GENERAL), disposing the previous set.
  auto CreateDeferredTargets(VkExtent2D extent) -> bool;
  auto CreateDescriptorPool() -> bool;
  auto CreateFrameSets() -> bool;
  // (Re)writes set 1's descriptors against the current pass images (called
  // after pool recreation and after target recreation on resize).
  void UpdatePassSet();
  auto CreatePassSet() -> bool;
  // Registers the procedural-environment texture in the bindless set and
  // records its indices for FrameData delivery.
  auto RegisterEnvironment() -> bool;
  // Replaces the loaded scene at runtime (drag-and-drop): the new model is
  // parsed first, so a failure keeps the current scene intact.
  auto LoadModel(const std::string &path) -> bool;

  // Binds sets 0-3 for `slot` (frame / pass / bindless / materials). Sets
  // without a live allocation are skipped.
  void BindAllSets(VkCommandBuffer cmd, std::uint32_t slot) const;

  // (Re)creates the timestamp query pool sized for the current frames in
  // flight (destroying any previous pool; callers guarantee an idle device).
  auto CreateTimestampPool() -> bool;
  // Reads the previous submission's pass timestamps for `slot` into
  // pass_timings_ (no-op while results are unavailable). Call only after
  // BeginFrame waited for that slot's previous submission.
  void UpdatePassTimings(std::uint32_t slot);
  // Writes timestamp `index` for `slot` (see kPassTimestampCount).
  void WritePassTimestamp(VkCommandBuffer cmd, std::uint32_t slot, std::uint32_t index);

  // Draw categories, in instance-array order: the first four are the
  // GBuffer pipeline variants, the last is forward-transparent. Shadow
  // casters are exactly the first four groups (a contiguous prefix).
  enum class DrawCategory : std::uint32_t {
    kOpaque = 0,
    kDoubleSided,
    kMirrored,
    kWireframe,
    kTransparent,
    kCount,
  };
  static constexpr std::uint32_t kDrawCategoryCount =
      static_cast<std::uint32_t>(DrawCategory::kCount);
  // Indirect argument buffers per slot: one per draw category plus shadow.
  static constexpr std::uint32_t kArgBufferCount = kDrawCategoryCount + 1;
  static constexpr std::uint32_t kShadowArgIndex = kDrawCategoryCount;

  // One primitive draw: mega-buffer ranges plus its instance record and
  // per-pass frustum test results (camera for GBuffer/transparency, light
  // frustum for shadow casters).
  struct DrawItem {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    DrawCategory category = DrawCategory::kOpaque;
    InstanceData instance{};
    bool camera_visible = true;
    bool shadow_visible = true;
  };

  // (Re)creates the per-slot instance/argument buffers sized for the
  // current scene's primitive count (destroying any previous set; callers
  // guarantee an idle device and allocate frame sets afterwards).
  auto EnsureDrawBuffers() -> bool;
  // Traverses the visible scene once into draw_items_, grouped by category
  // (instance array order), and refreshes the stats counters.
  void BuildDrawList(const std::vector<glm::mat4> &worlds);
  // Writes this frame's instance records and (indirect mode) argument
  // buffers for `slot` from draw_items_. Safe after BeginFrame waited.
  auto WriteDrawBuffers(std::uint32_t slot) -> bool;
  // Pipeline for a draw category in the active draw mode.
  [[nodiscard]]
  auto CategoryPipeline(DrawCategory category) const -> VkPipeline;
  // Per-frame recording helpers called by RenderFrame.
  auto PrepareFrameUniforms(std::uint32_t slot) -> Result;
  auto BuildWorldMatrices() const -> std::vector<glm::mat4>;
  void RecordShadowPass(VkCommandBuffer cmd, const std::vector<glm::mat4> &worlds,
                        std::uint32_t slot);
  void RecordGBufferPass(VkCommandBuffer cmd, const std::vector<glm::mat4> &worlds,
                         std::uint32_t slot);
  void RecordLightingPass(VkCommandBuffer cmd, std::uint32_t slot);
  // Forward transparent geometry (+ selection highlight) into HDR, testing
  // against the GBuffer depth.
  void RecordTransparencyPass(VkCommandBuffer cmd, const std::vector<glm::mat4> &worlds,
                              std::uint32_t slot);
  void RecordTonemapPass(VkCommandBuffer cmd, std::uint32_t slot);
  void RecordUiPass(VkCommandBuffer cmd);
  void RecordCaptureCopy(VkCommandBuffer cmd, std::optional<vkw::Buffer> &capture_buffer);
  void FinishCapture(std::optional<vkw::Buffer> &capture_buffer);
  auto RenderFrame() -> Result;

  // GPU pass timestamps: one boundary before each recorded pass plus the
  // final boundary (shadow/gbuffer/lighting/transparency/tonemap/ui = 6
  // segments, 7 timestamps) per frame slot.
  static constexpr std::uint32_t kPassTimestampCount = 7;
  VkQueryPool timestamp_pool_ = VK_NULL_HANDLE;
  float timestamp_period_ns_ = 0.0F;
  PassTimings pass_timings_{};

  std::string default_model_path_;
  std::string model_path_;
  std::unique_ptr<GltfScene> scene_;

  SDL_Window *window_ = nullptr;
  vkw::Instance instance_;
  vkw::Device device_;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  vkw::Swapchain swapchain_;
  vkw::FrameSync frame_sync_;
  std::vector<vkw::CommandPool> pools_;
  std::vector<VkCommandBuffer> command_buffers_;

  vkw::Allocator allocator_;
  vkw::Uploader uploader_;
  // Descriptor set 0 (frame), set 1 (pass) and set 3 (materials) layouts;
  // set 2 (bindless) is owned by bindless_ below.
  vkw::DescriptorSetLayout frame_layout_;
  vkw::DescriptorSetLayout pass_layout_;
  vkw::DescriptorSetLayout material_layout_;
  vkw::DescriptorPool descriptor_pool_;
  PipelineSet pipelines_;
  BindlessResources bindless_;

  // Deferred targets at swapchain extent: GBuffer attachments + HDR.
  vkw::Image depth_image_;
  vkw::ImageView depth_view_;
  std::array<vkw::Image, kGBufferCount> gbuffer_images_;
  std::array<vkw::ImageView, kGBufferCount> gbuffer_views_;
  vkw::Image hdr_image_;
  vkw::ImageView hdr_view_;

  // Directional shadow map (single cascade, sampled via set 1 binding 3).
  vkw::Image shadow_image_;
  vkw::ImageView shadow_view_;
  vkw::Sampler shadow_sampler_;
  vkw::DescriptorSet pass_set_;
  // Procedural environment texture, registered in the bindless set.
  GpuTexture env_texture_;
  // Per-slot frame uniform buffers (set 0) and their descriptor sets.
  std::vector<vkw::Buffer> frame_ubos_;
  std::vector<vkw::DescriptorSet> frame_sets_;

  // Per-frame draw list (grouped by category) and its scratch staging, plus
  // the per-slot instance-data buffers (SSBO / instanced vertex source) and
  // indirect argument buffers. Scratch vectors are reused across frames.
  std::vector<DrawItem> draw_items_;
  std::vector<DrawItem> draw_grouped_;
  std::vector<InstanceData> instance_scratch_;
  std::vector<VkDrawIndexedIndirectCommand> arg_scratch_;
  std::array<std::uint32_t, kDrawCategoryCount> draw_category_bases_{};
  std::array<std::uint32_t, kDrawCategoryCount> draw_category_counts_{};
  // Camera-visible counts per category (indirect draw counts) and the
  // shadow-visible caster count, refreshed by BuildDrawList.
  std::array<std::uint32_t, kDrawCategoryCount> draw_visible_counts_{};
  std::uint32_t draw_shadow_visible_count_ = 0;
  // This frame's frustums (camera from the current view-projection, light
  // from the fitted shadow camera stored by PrepareFrameUniforms).
  Frustum camera_frustum_{};
  Frustum light_frustum_{};
  glm::mat4 light_view_proj_{1.0F};
  std::vector<vkw::Buffer> instance_buffers_;
  std::vector<std::array<vkw::Buffer, kArgBufferCount>> arg_buffers_;

  // GPU-side scene resources (buffers, textures, material SSBO).
  SceneGpu scene_gpu_;

  // Debug UI component (owns the ImGui context and all widget state) plus
  // the plain state structs it edits through UiContext.
  DebugUi ui_;
  CameraController camera_;
  AnimationPlayer animation_;
  float anim_start_time_ = -1.0F;
  std::uint32_t capture_sequence_ = 0;
  double elapsed_seconds_ = 0.0;
  LightingState lighting_;
  RenderSettings settings_;

  // Mouse-orbit state driven from SDL events.
  bool mouse_orbiting_ = false;
  bool mouse_panning_ = false;

  std::uint64_t last_ticks_ns_ = 0;
  bool start_fps_ = false;

  ScreenshotConfig screenshot_;
  int max_frames_ = 0;
  std::uint64_t frames_presented_ = 0;
  double frame_ms_ema_ = 0.0;
  float last_frame_ms_ = 0.0F;
  std::uint32_t last_draw_calls_ = 0;
  std::uint32_t last_triangles_ = 0;
  bool initialized_ = false;
};

}  // namespace vkr
