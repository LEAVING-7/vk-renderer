#include "render/Renderer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>

#include "core/GpuCommon.hpp"
#include "core/Log.hpp"
#include "core/MathUtil.hpp"
#include "render/ShaderLayout.hpp"
#include "vkw/Commands.hpp"

#include <glm/gtc/type_ptr.hpp>

namespace vkr {
namespace {

auto SrgbToLinear(float value) -> float {
  return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

auto LightDirection(const LightingState &lighting) -> glm::vec3 {
  const float az = lighting.azimuth_deg * kPi / 180.0F;
  const float el = lighting.elevation_deg * kPi / 180.0F;
  return glm::vec3(std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az));
}

auto CountScenePrimitives(const Scene &scene) -> std::uint32_t {
  const ModelData &model = scene.Model();
  const SceneNodes &nodes = scene.Nodes();
  std::uint32_t total = 0;
  for (std::size_t i = 0; i < nodes.mesh.size(); ++i) {
    const std::int32_t mesh = nodes.mesh[i];
    if (mesh >= 0 && static_cast<std::size_t>(mesh) < model.meshes.size()) {
      total += static_cast<std::uint32_t>(
          model.meshes[static_cast<std::size_t>(mesh)].primitives.size());
    }
  }
  return std::max(total, 1U);
}

}  // namespace

Renderer::Renderer(GpuContext &context)
    : context_(context),
      device_(context.Device()),
      allocator_(context.Allocator()),
      uploader_(context.Uploader()) {}

Renderer::~Renderer() { Shutdown(); }

auto Renderer::Init(Scene &scene, RenderScene &render_scene, VkExtent2D initial_extent, bool vsync)
    -> bool {
  Shutdown();
  if (!layouts_.Init(device_, context_.Bindless().Layout())) {
    vkr::log::Error("failed to create pass descriptor layouts");
    return false;
  }
  if (!frame_loop_.Init(device_, context_.Surface(), initial_extent, vsync)) {
    vkr::log::Error("failed to initialize frame loop / swapchain");
    Shutdown();
    return false;
  }
  gbuffer_formats_ = RenderTargets::SelectFormats(device_);
  if (!targets_.Create(device_, allocator_, uploader_, frame_loop_.Extent(), gbuffer_formats_)) {
    Shutdown();
    return false;
  }
  if (!cull_pass_.Init(device_, layouts_)) {
    Shutdown();
    return false;
  }
  if (!shadow_pass_.Init(device_, layouts_, allocator_, uploader_)) {
    Shutdown();
    return false;
  }
  if (!hiz_pass_.Init(device_)) {
    Shutdown();
    return false;
  }
  if (!gbuffer_pass_.Init(device_, layouts_, gbuffer_formats_)) {
    Shutdown();
    return false;
  }
  if (!ao_pass_.Init(device_, layouts_)) {
    Shutdown();
    return false;
  }
  if (!lighting_pass_.Init(device_, layouts_)) {
    Shutdown();
    return false;
  }
  if (!transparent_pass_.Init(device_, layouts_)) {
    Shutdown();
    return false;
  }
  if (!tonemap_pass_.Init(device_, layouts_, frame_loop_.Format())) {
    Shutdown();
    return false;
  }
  if (!frame_resources_.Init(device_, allocator_, layouts_)) {
    Shutdown();
    return false;
  }
  if (!profiler_.Init(device_)) {
    Shutdown();
    return false;
  }
  initialized_ = true;
  if (!SetScene(scene, render_scene)) {
    Shutdown();
    return false;
  }
  return true;
}

auto Renderer::EnsureDrawBuffers(Scene &scene, RenderScene &render_scene) -> bool {
  const std::uint32_t capacity = CountScenePrimitives(scene);
  const std::uint64_t retire_value = frame_loop_.LastSubmittedValue();
  return render_scene.EnsureObjectCapacity(device_, allocator_, context_.Deletion(), capacity,
                                           retire_value)
         && frame_resources_.EnsureDrawCapacity(device_, allocator_, context_.Deletion(), capacity,
                                                retire_value);
}

auto Renderer::SetScene(Scene &scene, RenderScene &render_scene) -> bool {
  if (!EnsureDrawBuffers(scene, render_scene)) {
    return false;
  }
  scene_ = &scene;
  render_scene_ = &render_scene;
  last_draw_calls_ = 0;
  last_triangles_ = 0;
  visibility_parity_ = 0;
  return true;
}

void Renderer::CollectGarbage() {
  context_.CollectGarbage(frame_loop_.CompletedTimelineValue(device_));
}

void Renderer::RecordInterFrameBarriers(VkCommandBuffer cmd) const {
  // Depth is written by the depth prepass (occlusion path) or GBuffer pass
  // and read by Hi-Z, lighting and transparent passes.
  vkw::CmdImageBarrier(
      device_, cmd, targets_.DepthImage(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_GENERAL,
      VK_IMAGE_LAYOUT_GENERAL,
      vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests | vkw::stage::kFragmentShader
          | vkw::stage::kComputeShader,
      vkw::access::kDepthStencilAttachmentWrite | vkw::access::kDepthStencilAttachmentRead
          | vkw::access::kShaderSampledRead,
      vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests,
      vkw::access::kDepthStencilAttachmentRead | vkw::access::kDepthStencilAttachmentWrite);
  for (std::size_t i = 0; i < kGBufferCount; ++i) {
    vkw::CmdImageBarrier(device_, cmd, targets_.GBufferImage(i), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kColorAttachmentOutput | vkw::stage::kFragmentShader,
                         vkw::access::kColorAttachmentWrite | vkw::access::kShaderSampledRead,
                         vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite);
  }
  vkw::CmdImageBarrier(device_, cmd, targets_.HdrImage(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput | vkw::stage::kFragmentShader,
                       vkw::access::kColorAttachmentWrite | vkw::access::kShaderSampledRead,
                       vkw::stage::kColorAttachmentOutput,
                       vkw::access::kColorAttachmentRead | vkw::access::kColorAttachmentWrite);
  vkw::CmdImageBarrier(
      device_, cmd, shadow_pass_.Image(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_GENERAL,
      VK_IMAGE_LAYOUT_GENERAL,
      vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests
          | vkw::stage::kFragmentShader,
      vkw::access::kDepthStencilAttachmentWrite | vkw::access::kShaderSampledRead,
      vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests,
      vkw::access::kDepthStencilAttachmentRead | vkw::access::kDepthStencilAttachmentWrite);
  vkw::CmdImageBarrier(device_, cmd, targets_.AoImage(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput | vkw::stage::kFragmentShader,
                       vkw::access::kColorAttachmentWrite | vkw::access::kShaderSampledRead,
                       vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite);
  if (targets_.HiZAvailable()) {
    vkw::CmdImageBarrier(device_, cmd, targets_.HiZImage(), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kComputeShader,
                         vkw::access::kShaderStorageWrite | vkw::access::kShaderSampledRead,
                         vkw::stage::kComputeShader, vkw::access::kShaderStorageWrite);
  }
}

void Renderer::RecordGBufferToLightingBarriers(VkCommandBuffer cmd) const {
  for (std::size_t i = 0; i < kGBufferCount; ++i) {
    vkw::CmdImageBarrier(device_, cmd, targets_.GBufferImage(i), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                         vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
  }
  vkw::CmdImageBarrier(device_, cmd, targets_.DepthImage(), VK_IMAGE_ASPECT_DEPTH_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests,
                       vkw::access::kDepthStencilAttachmentWrite, vkw::stage::kFragmentShader,
                       vkw::access::kShaderSampledRead);
}

void Renderer::RecordOcclusionPhase2Barriers(VkCommandBuffer cmd) const {
  // Phase 2 loads the phase-1 GBuffer/depth attachments and writes newly
  // visible geometry on top; make phase-1 writes and the Hi-Z depth reads
  // visible before the second rendering scope.
  for (std::size_t i = 0; i < kGBufferCount; ++i) {
    vkw::CmdImageBarrier(device_, cmd, targets_.GBufferImage(i), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                         vkw::stage::kColorAttachmentOutput,
                         vkw::access::kColorAttachmentRead | vkw::access::kColorAttachmentWrite);
  }
  vkw::CmdImageBarrier(
      device_, cmd, targets_.DepthImage(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_GENERAL,
      VK_IMAGE_LAYOUT_GENERAL,
      vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests | vkw::stage::kComputeShader,
      vkw::access::kDepthStencilAttachmentWrite | vkw::access::kShaderSampledRead,
      vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests,
      vkw::access::kDepthStencilAttachmentRead | vkw::access::kDepthStencilAttachmentWrite);
}

void Renderer::RecordLightingToTransparentBarriers(VkCommandBuffer cmd) const {
  vkw::CmdImageBarrier(device_, cmd, targets_.HdrImage(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                       vkw::stage::kColorAttachmentOutput,
                       vkw::access::kColorAttachmentRead | vkw::access::kColorAttachmentWrite);
  vkw::CmdImageBarrier(
      device_, cmd, targets_.DepthImage(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_GENERAL,
      VK_IMAGE_LAYOUT_GENERAL, vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead,
      vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests,
      vkw::access::kDepthStencilAttachmentRead | vkw::access::kDepthStencilAttachmentWrite);
}

void Renderer::RecordTransparentToTonemapBarriers(VkCommandBuffer cmd) const {
  vkw::CmdImageBarrier(device_, cmd, targets_.HdrImage(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                       vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
}

auto Renderer::PrepareFrameUniforms(std::uint32_t slot, const FrameInput &input,
                                    const ShadowCascades &cascades, const FrameData &frame_data)
    -> bool {
  FrameUniforms uniforms{};
  const glm::mat4 view_proj = input.projection * input.view;
  std::memcpy(uniforms.camera.view_proj, glm::value_ptr(view_proj),
              sizeof(uniforms.camera.view_proj));
  const glm::mat4 inv_view_proj = glm::inverse(view_proj);
  std::memcpy(uniforms.camera.inv_view_proj, glm::value_ptr(inv_view_proj),
              sizeof(uniforms.camera.inv_view_proj));
  std::memcpy(uniforms.camera.view, glm::value_ptr(input.view), sizeof(uniforms.camera.view));
  uniforms.camera.camera_pos[0] = input.eye.x;
  uniforms.camera.camera_pos[1] = input.eye.y;
  uniforms.camera.camera_pos[2] = input.eye.z;
  uniforms.camera.camera_pos[3] = 1.0F;
  uniforms.camera.proj_params[0] = input.near_plane;
  uniforms.camera.proj_params[1] = input.far_plane;
  uniforms.frame = frame_data;

  const LightingState &lighting = *input.lighting;
  const glm::vec3 light_dir = LightDirection(lighting);
  uniforms.lighting.light_dir[0] = light_dir.x;
  uniforms.lighting.light_dir[1] = light_dir.y;
  uniforms.lighting.light_dir[2] = light_dir.z;
  uniforms.lighting.light_dir[3] = 0.0F;
  uniforms.lighting.light_color[0] = lighting.intensity;
  uniforms.lighting.light_color[1] = lighting.intensity;
  uniforms.lighting.light_color[2] = lighting.intensity;
  uniforms.lighting.light_color[3] = 1.0F;
  for (std::size_t i = 0; i < kShadowCascadeCount; ++i) {
    std::memcpy(uniforms.lighting.light_view_proj[i], glm::value_ptr(cascades.light_view_proj[i]),
                sizeof(cascades.light_view_proj[i]));
  }
  uniforms.lighting.shadow_params[0] = input.settings->shadow_enabled ? 1.0F : 0.0F;
  uniforms.lighting.shadow_params[2] = static_cast<float>(kShadowMapSize);
  uniforms.lighting.shadow_params[3] = static_cast<float>(kShadowCascadeCount);
  for (std::size_t i = 0; i < 3; ++i) {
    uniforms.lighting.cascade_splits[i] = cascades.splits[i];
    uniforms.lighting.cascade_texel[i] = cascades.texel_world[i];
  }
  uniforms.lighting.env_params[0] = lighting.env_intensity;
  uniforms.lighting.env_params[1] = context_.Environment().prefilter_max_mip;
  if (!frame_resources_.WriteFrameUniforms(slot, uniforms)) {
    vkr::log::Error("failed to write frame uniform buffer");
    return false;
  }
  return true;
}

auto Renderer::Render(FrameInput &input) -> Result {
  if (!initialized_ || scene_ == nullptr || render_scene_ == nullptr || input.settings == nullptr
      || input.lighting == nullptr) {
    return Result::kFailure;
  }
  const auto frame_start = std::chrono::steady_clock::now();
  bool recreated = false;
  if (!frame_loop_.EnsureSwapchain(device_, context_.Surface(), input.extent, input.settings->vsync,
                                   recreated)) {
    return Result::kFailure;
  }
  if (recreated || targets_.Extent().width != frame_loop_.Extent().width
      || targets_.Extent().height != frame_loop_.Extent().height) {
    if (!targets_.Create(device_, allocator_, uploader_, frame_loop_.Extent(), gbuffer_formats_)) {
      return Result::kFailure;
    }
  }
  const std::uint32_t object_count = CountScenePrimitives(*scene_);
  if (object_count > frame_resources_.Capacity()
      || object_count > render_scene_->ObjectCapacity()) {
    if (!EnsureDrawBuffers(*scene_, *render_scene_)) {
      vkr::log::Error("failed to grow draw buffers for scene objects");
      return Result::kFailure;
    }
  }

  FrameContext frame;
  const FrameBeginResult begin = frame_loop_.BeginFrame(device_, frame);
  if (begin == FrameBeginResult::kSkip) {
    CollectGarbage();
    return Result::kSkipped;
  }
  if (begin == FrameBeginResult::kFailure) {
    return Result::kFailure;
  }
  (void)profiler_.ReadPrevious(device_, frame.slot, pass_timings_);
  std::array<std::uint32_t, FrameResources::kCountEntryCount> gpu_counts{};
  if (frame_resources_.ReadStats(frame.slot, gpu_counts)) {
    last_draw_calls_ = gpu_counts[FrameResources::kVisibleDrawCountIndex];
    last_triangles_ = gpu_counts[FrameResources::kVisibleTriangleIndex];
  }

  const glm::vec3 light_dir = LightDirection(*input.lighting);
  glm::vec3 shadow_bounds_min(0.0F);
  glm::vec3 shadow_bounds_max(0.0F);
  bool has_shadow_bounds = scene_->ComputeWorldBounds(shadow_bounds_min, shadow_bounds_max, true);
  if (!has_shadow_bounds) {
    has_shadow_bounds = scene_->ComputeWorldBounds(shadow_bounds_min, shadow_bounds_max, false);
  }
  const ShadowCascades cascades =
      FitShadowCascades(input.view, input.projection, input.eye, light_dir, input.near_plane,
                        input.far_plane, has_shadow_bounds, shadow_bounds_min, shadow_bounds_max);

  const VkExtent2D extent = frame_loop_.Extent();
  FrameData frame_data{};
  frame_data.viewport_size[0] = static_cast<float>(extent.width);
  frame_data.viewport_size[1] = static_cast<float>(extent.height);
  frame_data.viewport_size[2] = 1.0F / frame_data.viewport_size[0];
  frame_data.viewport_size[3] = 1.0F / frame_data.viewport_size[1];
  frame_data.misc[0] = static_cast<float>(input.time_seconds);
  frame_data.misc[1] = static_cast<float>(frames_presented_);
  frame_data.misc[2] = static_cast<float>(input.settings->debug_mode);
  frame_data.misc[3] = input.lighting->exposure;
  const float *clear = input.settings->clear_color;
  frame_data.clear_color[0] = SrgbToLinear(clear[0]);
  frame_data.clear_color[1] = SrgbToLinear(clear[1]);
  frame_data.clear_color[2] = SrgbToLinear(clear[2]);
  frame_data.clear_color[3] = clear[3];
  const EnvironmentIndices &env = context_.Environment();
  frame_data.env_indices[0] = env.prefiltered_cube;
  frame_data.env_indices[1] = env.prefiltered_sampler;
  frame_data.env_indices[2] = env.irradiance_cube;
  frame_data.env_indices[3] = env.irradiance_sampler;
  frame_data.env2_indices[0] = env.dfg_lut;
  frame_data.env2_indices[1] = env.dfg_sampler;
  frame_data.material_table = context_.Materials().Address();
  frame_data.instance_table = render_scene_->InstanceAddress(frame.slot);
  if (!PrepareFrameUniforms(frame.slot, input, cascades, frame_data)) {
    return Result::kFailure;
  }

  const bool effective_wireframe = input.settings->wireframe && gbuffer_pass_.WireframeAvailable();
  const bool use_occlusion = input.settings->occlusion_culling && targets_.HiZAvailable()
                             && hiz_pass_.Available() && !effective_wireframe
                             && render_scene_->Ready() && render_scene_->VisibilityAddress(0) != 0
                             && render_scene_->VisibilityAddress(1) != 0;
  const FrameResources::IndirectSet camera_indirect =
      use_occlusion ? FrameResources::IndirectSet::kOcclusion : FrameResources::IndirectSet::kCull;
  draw_list_.Build(*scene_, *render_scene_, input.view, *input.settings,
                   gbuffer_pass_.WireframeAvailable());
  if (!draw_list_.Write(*render_scene_, frame.slot)) {
    vkr::log::Error("failed to upload frame draw buffers");
    return Result::kFailure;
  }

  const VkCommandBuffer cmd = frame.cmd;
  VKW_ASSERT(device_->vkResetCommandBuffer(cmd, 0) == VK_SUCCESS);
  const VkCommandBufferBeginInfo begin_info{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
  };
  VKW_ASSERT(device_->vkBeginCommandBuffer(cmd, &begin_info) == VK_SUCCESS);
  profiler_.BeginFrame(cmd, frame.slot, device_);

  RecordInterFrameBarriers(cmd);

  profiler_.Write(cmd, frame.slot, 0, device_);
  cull_pass_.RecordFrustum(cmd, device_, frame_resources_, frame.slot, *render_scene_, draw_list_,
                           *input.settings, !use_occlusion);
  profiler_.Write(cmd, frame.slot, 1, device_);
  if (input.settings->shadow_enabled) {
    shadow_pass_.Record(cmd, device_, frame_resources_, context_.Bindless(), *render_scene_,
                        frame.slot, cascades.light_view_proj);
    // Shadow depth writes must be visible to fragment-stage sampling in
    // lighting and transparent passes.
    vkw::CmdImageBarrier(device_, cmd, shadow_pass_.Image(), VK_IMAGE_ASPECT_DEPTH_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kLateFragmentTests, vkw::access::kDepthStencilAttachmentWrite,
                         vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
  }
  profiler_.Write(cmd, frame.slot, 2, device_);
  const std::uint64_t prev_visibility_address =
      render_scene_->VisibilityAddress(visibility_parity_);
  const std::uint64_t current_visibility_address =
      render_scene_->VisibilityAddress(visibility_parity_ ^ 1U);
  if (use_occlusion) {
    // Phase 1: draw last frame's visible set into depth + GBuffer.
    cull_pass_.RecordPrevious(cmd, device_, frame_resources_, frame.slot, *render_scene_,
                              draw_list_, prev_visibility_address);
    gbuffer_pass_.Record(cmd, device_, targets_, frame_resources_, context_.Bindless(), draw_list_,
                         *render_scene_, frame.slot, FrameResources::IndirectSet::kPrevious, false);
    vkw::CmdImageBarrier(device_, cmd, targets_.DepthImage(), VK_IMAGE_ASPECT_DEPTH_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kEarlyFragmentTests | vkw::stage::kLateFragmentTests,
                         vkw::access::kDepthStencilAttachmentWrite, vkw::stage::kComputeShader,
                         vkw::access::kShaderSampledRead);
    // Build Hi-Z from phase-1 depth, then test all frustum objects and emit
    // phase-2 draws for objects that were not already drawn.
    hiz_pass_.Record(cmd, device_, targets_, extent);
    vkw::CmdImageBarrier(device_, cmd, targets_.HiZImage(), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kComputeShader, vkw::access::kShaderStorageWrite,
                         vkw::stage::kComputeShader, vkw::access::kShaderSampledRead);
    cull_pass_.RecordOcclusion(cmd, device_, frame_resources_, frame.slot, *render_scene_,
                               draw_list_, targets_.HiZView(),
                               context_.Bindless().DummyNearestSampler(), targets_.HiZMipCount(),
                               prev_visibility_address, current_visibility_address, true);
    RecordOcclusionPhase2Barriers(cmd);
  }
  profiler_.Write(cmd, frame.slot, 3, device_);
  if (use_occlusion) {
    gbuffer_pass_.Record(cmd, device_, targets_, frame_resources_, context_.Bindless(), draw_list_,
                         *render_scene_, frame.slot, FrameResources::IndirectSet::kOcclusion, true);
  } else {
    gbuffer_pass_.Record(cmd, device_, targets_, frame_resources_, context_.Bindless(), draw_list_,
                         *render_scene_, frame.slot, FrameResources::IndirectSet::kCull, false);
  }
  RecordGBufferToLightingBarriers(cmd);
  profiler_.Write(cmd, frame.slot, 4, device_);
  ao_pass_.Record(cmd, device_, targets_, frame_resources_, context_.Bindless(), frame.slot);
  vkw::CmdImageBarrier(device_, cmd, targets_.AoImage(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                       vkw::stage::kFragmentShader, vkw::access::kShaderSampledRead);
  profiler_.Write(cmd, frame.slot, 5, device_);
  lighting_pass_.Record(cmd, device_, targets_, frame_resources_, context_.Bindless(),
                        shadow_pass_.ArrayView(), shadow_pass_.Sampler(), targets_.AoView(),
                        frame.slot);
  RecordLightingToTransparentBarriers(cmd);
  profiler_.Write(cmd, frame.slot, 6, device_);
  transparent_pass_.Record(cmd, device_, targets_, frame_resources_, context_.Bindless(),
                           draw_list_, *scene_, *render_scene_, shadow_pass_.ArrayView(),
                           shadow_pass_.Sampler(), targets_.AoView(), input.selected_node,
                           frame.slot, camera_indirect);
  RecordTransparentToTonemapBarriers(cmd);
  profiler_.Write(cmd, frame.slot, 7, device_);

  vkw::CmdTransitionSwapchainToGeneral(device_, cmd, frame_loop_.Swapchain().Image());
  tonemap_pass_.Record(cmd, device_, extent, targets_.HdrView(),
                       frame_loop_.Swapchain().ImageView(), frame_resources_, context_.Bindless(),
                       frame.slot);
  // Tonemap -> UI: the same swapchain image is read/written by the overlay.
  vkw::CmdImageBarrier(device_, cmd, frame_loop_.Swapchain().Image(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                       vkw::stage::kColorAttachmentOutput,
                       vkw::access::kColorAttachmentRead | vkw::access::kColorAttachmentWrite);
  profiler_.Write(cmd, frame.slot, 8, device_);
  ui_pass_.Record(cmd, device_, extent, frame_loop_.Swapchain().ImageView(), input.ui_draw_data);

  std::optional<vkw::Buffer> capture_buffer;
  const bool want_capture = input.settings->capture_screenshot;
  if (want_capture) {
    vkw::CmdImageBarrier(device_, cmd, frame_loop_.Swapchain().Image(), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                         vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                         vkw::stage::kTransfer, vkw::access::kTransferRead);
    capture_.RecordCopy(cmd, device_, frame_loop_.Swapchain(), allocator_, capture_buffer);
  }
  profiler_.Write(cmd, frame.slot, 9, device_);
  if (capture_buffer.has_value()) {
    vkw::CmdImageBarrier(device_, cmd, frame_loop_.Swapchain().Image(), VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                         vkw::stage::kColorAttachmentOutput | vkw::stage::kTransfer,
                         vkw::access::kColorAttachmentWrite | vkw::access::kTransferRead,
                         vkw::stage::kNone, vkw::access::kNone);
  } else {
    vkw::CmdTransitionSwapchainToPresent(device_, cmd, frame_loop_.Swapchain().Image());
  }
  VKW_ASSERT(device_->vkEndCommandBuffer(cmd) == VK_SUCCESS);

  const FramePresentResult present = frame_loop_.EndFrame(device_, frame);
  if (present == FramePresentResult::kFailure) {
    return Result::kFailure;
  }
  if (use_occlusion) {
    visibility_parity_ ^= 1U;
  }
  if (present == FramePresentResult::kOutOfDate) {
    CollectGarbage();
    return Result::kSkipped;
  }
  ++frames_presented_;
  const double frame_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frame_start)
          .count();
  frame_ms_ema_ = frame_ms_ema_ == 0.0 ? frame_ms : frame_ms_ema_ * 0.9 + frame_ms * 0.1;
  last_frame_ms_ = static_cast<float>(frame_ms);
  if (want_capture) {
    if (capture_buffer.has_value()) {
      capture_.Finish(device_, frame_loop_.Swapchain(), capture_buffer);
    }
    input.settings->capture_screenshot = false;
  }
  CollectGarbage();
  return Result::kPresented;
}

void Renderer::Shutdown() {
  if (initialized_ || device_) {
    device_->vkDeviceWaitIdle(device_.Handle());
  }
  capture_ = Capture{};
  draw_list_ = DrawList{};
  profiler_.Shutdown();
  frame_resources_.Shutdown();
  visibility_parity_ = 0;
  tonemap_pass_.Shutdown();
  transparent_pass_.Shutdown();
  lighting_pass_.Shutdown();
  ao_pass_.Shutdown();
  gbuffer_pass_.Shutdown();
  hiz_pass_.Shutdown();
  shadow_pass_.Shutdown();
  cull_pass_.Shutdown();
  targets_.Destroy();
  frame_loop_.Shutdown();
  layouts_.Shutdown();
  scene_ = nullptr;
  render_scene_ = nullptr;
  initialized_ = false;
}

}  // namespace vkr
