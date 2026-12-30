#include "render/Renderer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>

#include "core/Log.hpp"
#include "core/MathUtil.hpp"
#include "gpu/GpuCommon.hpp"
#include "render/LightClusters.hpp"
#include "render/ShaderLayout.hpp"
#include "render/Taa.hpp"
#include "vkw/Commands.hpp"

#include <glm/gtc/type_ptr.hpp>

namespace vkr {
namespace {

auto SrgbToLinear(float value) -> float {
  return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

}  // namespace

Renderer::Renderer(GpuContext &context)
    : context_(context),
      device_(context.Device()),
      allocator_(context.Allocator()),
      uploader_(context.Uploader()) {}

Renderer::~Renderer() { Shutdown(); }

auto Renderer::Init(RenderWorld &world, VkExtent2D initial_extent, bool vsync) -> bool {
  Shutdown();
  world_ = &world;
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
  frame_graph_.Reset();
  graph_resources_.fill(FrameGraph::kInvalidResource);
  graph_resources_[kGraphDepth] =
      frame_graph_.RegisterImage("depth", targets_.DepthImage(), VK_IMAGE_ASPECT_DEPTH_BIT);
  for (std::uint32_t i = 0; i < 4; ++i) {
    graph_resources_[kGraphGBuffer0 + i] =
        frame_graph_.RegisterImage("gbuffer", targets_.GBufferImage(i), VK_IMAGE_ASPECT_COLOR_BIT);
  }
  graph_resources_[kGraphHdr] =
      frame_graph_.RegisterImage("hdr", targets_.HdrImage(), VK_IMAGE_ASPECT_COLOR_BIT);
  graph_resources_[kGraphAo] =
      frame_graph_.RegisterImage("ao", targets_.AoImage(), VK_IMAGE_ASPECT_COLOR_BIT);
  graph_resources_[kGraphShadow] =
      frame_graph_.RegisterImage("shadow", shadow_pass_.Image(), VK_IMAGE_ASPECT_DEPTH_BIT);
  for (std::uint32_t i = 0; i < RenderTargets::kBloomMipCount; ++i) {
    graph_resources_[kGraphBloom0 + i] =
        frame_graph_.RegisterImage("bloom", targets_.BloomImage(i), VK_IMAGE_ASPECT_COLOR_BIT);
  }
  for (std::uint32_t i = 0; i < RenderTargets::kTaaHistoryCount; ++i) {
    graph_resources_[kGraphTaa0 + i] =
        frame_graph_.RegisterImage("taa_history", targets_.TaaImage(i), VK_IMAGE_ASPECT_COLOR_BIT);
  }
  graph_resources_[kGraphHiZ] =
      frame_graph_.RegisterImage("hiz", targets_.HiZImage(), VK_IMAGE_ASPECT_COLOR_BIT);
  if (!hiz_pass_.Init(device_)) {
    Shutdown();
    return false;
  }
  if (!light_cluster_pass_.Init(device_, layouts_)) {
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
  if (!sky_pass_.Init(device_, layouts_)) {
    Shutdown();
    return false;
  }
  if (!transparent_pass_.Init(device_, layouts_)) {
    Shutdown();
    return false;
  }
  if (!bloom_pass_.Init(device_, layouts_)) {
    Shutdown();
    return false;
  }
  if (!taa_pass_.Init(device_, layouts_)) {
    Shutdown();
    return false;
  }
  prev_taa_view_proj_ = glm::mat4(1.0F);
  taa_history_index_ = 0;
  taa_sample_index_ = 0;
  taa_history_valid_ = false;
  const VkSamplerCreateInfo post_sampler_info{
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_LINEAR,
      .minFilter = VK_FILTER_LINEAR,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .maxLod = 0.0F,
  };
  post_sampler_ = allocator_.CreateSampler(post_sampler_info);
  if (!post_sampler_) {
    vkr::log::Error("failed to create post-process sampler");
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
  if (!EnsureDrawBuffers(std::max(world_->ObjectHighWater(), 1U), 64U,
                         FrameResources::kCountEntryCount, 64U)) {
    Shutdown();
    return false;
  }
  return true;
}

auto Renderer::EnsureDrawBuffers(std::uint32_t object_capacity, std::uint32_t arg_capacity,
                                 std::uint32_t count_capacity, std::uint32_t bucket_capacity)
    -> bool {
  const std::uint64_t retire_value = frame_loop_.LastSubmittedValue();
  return world_->EnsureObjectCapacity(device_, allocator_, context_.Deletion(), object_capacity,
                                      retire_value)
         && frame_resources_.EnsureDrawCapacity(device_, allocator_, context_.Deletion(),
                                                arg_capacity, count_capacity, bucket_capacity,
                                                retire_value);
}

void Renderer::UpdateGraphTargetResources() {
  frame_graph_.SetImage(graph_resources_[kGraphDepth], targets_.DepthImage(),
                        VK_IMAGE_ASPECT_DEPTH_BIT);
  for (std::uint32_t i = 0; i < 4; ++i) {
    frame_graph_.SetImage(graph_resources_[kGraphGBuffer0 + i], targets_.GBufferImage(i),
                          VK_IMAGE_ASPECT_COLOR_BIT);
  }
  frame_graph_.SetImage(graph_resources_[kGraphHdr], targets_.HdrImage(),
                        VK_IMAGE_ASPECT_COLOR_BIT);
  frame_graph_.SetImage(graph_resources_[kGraphAo], targets_.AoImage(), VK_IMAGE_ASPECT_COLOR_BIT);
  for (std::uint32_t i = 0; i < RenderTargets::kBloomMipCount; ++i) {
    frame_graph_.SetImage(graph_resources_[kGraphBloom0 + i], targets_.BloomImage(i),
                          VK_IMAGE_ASPECT_COLOR_BIT);
  }
  for (std::uint32_t i = 0; i < RenderTargets::kTaaHistoryCount; ++i) {
    frame_graph_.SetImage(graph_resources_[kGraphTaa0 + i], targets_.TaaImage(i),
                          VK_IMAGE_ASPECT_COLOR_BIT);
  }
  frame_graph_.SetImage(graph_resources_[kGraphHiZ], targets_.HiZImage(),
                        VK_IMAGE_ASPECT_COLOR_BIT);
}

void Renderer::CollectGarbage() {
  const std::uint64_t completed = frame_loop_.CompletedTimelineValue(device_);
  context_.CollectGarbage(completed);
  if (world_ != nullptr) {
    world_->CollectGarbage(completed, frame_loop_.LastSubmittedValue());
  }
}

auto Renderer::PrepareFrameUniforms(std::uint32_t slot, const FrameInput &input,
                                    const glm::mat4 &render_view_proj,
                                    const ShadowCascades &cascades, const FrameData &frame_data)
    -> bool {
  FrameUniforms uniforms{};
  std::memcpy(uniforms.camera.view_proj, glm::value_ptr(render_view_proj),
              sizeof(uniforms.camera.view_proj));
  const glm::mat4 inv_view_proj = glm::inverse(render_view_proj);
  std::memcpy(uniforms.camera.inv_view_proj, glm::value_ptr(inv_view_proj),
              sizeof(uniforms.camera.inv_view_proj));
  std::memcpy(uniforms.camera.view, glm::value_ptr(input.view.view), sizeof(uniforms.camera.view));
  uniforms.camera.camera_pos[0] = input.view.eye.x;
  uniforms.camera.camera_pos[1] = input.view.eye.y;
  uniforms.camera.camera_pos[2] = input.view.eye.z;
  uniforms.camera.camera_pos[3] = 1.0F;
  uniforms.camera.proj_params[0] = input.view.near_plane;
  uniforms.camera.proj_params[1] = input.view.far_plane;
  uniforms.frame = frame_data;

  const LightDesc &light = world_->PrimaryLight();
  const float light_length = glm::length(light.direction);
  const glm::vec3 light_dir =
      light_length > 0.0F ? light.direction / light_length : glm::vec3(0.0F, 1.0F, 0.0F);
  uniforms.lighting.light_dir[0] = light_dir.x;
  uniforms.lighting.light_dir[1] = light_dir.y;
  uniforms.lighting.light_dir[2] = light_dir.z;
  uniforms.lighting.light_dir[3] = 0.0F;
  uniforms.lighting.light_color[0] = light.color.x * light.intensity;
  uniforms.lighting.light_color[1] = light.color.y * light.intensity;
  uniforms.lighting.light_color[2] = light.color.z * light.intensity;
  uniforms.lighting.light_color[3] = 1.0F;
  for (std::size_t i = 0; i < kShadowCascadeCount; ++i) {
    std::memcpy(uniforms.lighting.light_view_proj[i], glm::value_ptr(cascades.light_view_proj[i]),
                sizeof(cascades.light_view_proj[i]));
  }
  uniforms.lighting.shadow_params[0] = input.settings->quality.shadow_enabled ? 1.0F : 0.0F;
  uniforms.lighting.shadow_params[2] = static_cast<float>(kShadowMapSize);
  uniforms.lighting.shadow_params[3] = static_cast<float>(kShadowCascadeCount);
  for (std::size_t i = 0; i < 3; ++i) {
    uniforms.lighting.cascade_splits[i] = cascades.splits[i];
    uniforms.lighting.cascade_texel[i] = cascades.texel_world[i];
  }
  uniforms.lighting.env_params[0] = input.settings->environment.env_intensity;
  uniforms.lighting.env_params[1] = context_.Environment().prefilter_max_mip;
  if (!frame_resources_.WriteFrameUniforms(slot, uniforms)) {
    vkr::log::Error("failed to write frame uniform buffer");
    return false;
  }
  return true;
}

auto Renderer::Render(FrameInput &input) -> Result {
  if (!initialized_ || world_ == nullptr || input.settings == nullptr) {
    return Result::kFailure;
  }
  if (input.view.target.index != 0) {
    vkr::log::Error("Renderer only supports the swapchain render target in this build");
    return Result::kFailure;
  }
  const auto frame_start = std::chrono::steady_clock::now();
  if (!world_->Commit(frame_loop_.LastSubmittedValue())) {
    return Result::kFailure;
  }
  bool recreated = false;
  const RenderSettings &settings = *input.settings;
  if (!frame_loop_.EnsureSwapchain(device_, context_.Surface(), input.extent, settings.vsync,
                                   recreated)) {
    return Result::kFailure;
  }
  if (recreated || targets_.Extent().width != frame_loop_.Extent().width
      || targets_.Extent().height != frame_loop_.Extent().height) {
    if (!targets_.Create(device_, allocator_, uploader_, frame_loop_.Extent(), gbuffer_formats_)) {
      return Result::kFailure;
    }
    UpdateGraphTargetResources();
    prev_taa_view_proj_ = glm::mat4(1.0F);
    taa_history_index_ = 0;
    taa_sample_index_ = 0;
    taa_history_valid_ = false;
  }
  const std::uint32_t object_count = std::max(world_->ObjectHighWater(), 1U);

  FrameContext frame;
  const FrameBeginResult begin = frame_loop_.BeginFrame(device_, frame);
  if (begin == FrameBeginResult::kSkip) {
    CollectGarbage();
    return Result::kSkipped;
  }
  if (begin == FrameBeginResult::kFailure) {
    return Result::kFailure;
  }
  const VkCommandBuffer cmd = frame.cmd;
  vkw::CmdResetCommandBuffer(device_, cmd);
  vkw::CmdBeginCommandBuffer(device_, cmd);
  if (!world_->RecordUploads(cmd, frame.slot, frame.timeline_value)) {
    vkr::log::Error("failed to record mesh uploads");
    return Result::kFailure;
  }
  if (!world_->UploadLights(frame.slot)) {
    vkr::log::Error("failed to upload local light buffer");
    return Result::kFailure;
  }
  // Build the draw list after RecordUploads so meshes uploaded this frame are
  // already active (important for the first frame and --capture).
  draw_list_.Build(*world_, input.view.view, settings, gbuffer_pass_.WireframeAvailable());
  const std::uint32_t bucket_count =
      std::max(static_cast<std::uint32_t>(draw_list_.GpuBuckets().size()), 1U);
  if (object_count > world_->ObjectCapacity()
      || draw_list_.TotalCommandCapacity() > frame_resources_.ArgCapacity()
      || draw_list_.TotalCountCapacity() > frame_resources_.CountCapacity()
      || bucket_count > frame_resources_.BucketCapacity()) {
    if (!EnsureDrawBuffers(object_count, draw_list_.TotalCommandCapacity(),
                           draw_list_.TotalCountCapacity(), bucket_count)) {
      vkr::log::Error("failed to grow draw buffers for render world objects");
      return Result::kFailure;
    }
  }
  (void)profiler_.ReadPrevious(device_, frame.slot, pass_timings_);
  std::array<std::uint32_t, FrameResources::kCountEntryCount> gpu_counts{};
  if (frame_resources_.ReadStats(frame.slot, gpu_counts)) {
    last_draw_calls_ = gpu_counts[FrameResources::kVisibleDrawCountIndex];
    last_triangles_ = gpu_counts[FrameResources::kVisibleTriangleIndex];
  }

  const VkExtent2D extent = frame_loop_.Extent();
  const LightClusterGrid cluster_grid = ChooseLightClusterGrid(extent.width, extent.height);
  const bool clusters_active = settings.quality.clustered_lights && world_->LightCount() > 0
                               && world_->ClusterAddress(frame.slot) != 0;
  const bool taa_active = settings.quality.taa_enabled && settings.debug.debug_mode == 0;
  glm::mat4 render_projection = input.view.projection;
  glm::vec2 jitter_px(0.0F);
  if (taa_active) {
    jitter_px = TaaJitterPixels(taa_sample_index_);
    render_projection =
        ApplyProjectionJitter(input.view.projection, jitter_px, static_cast<float>(extent.width),
                              static_cast<float>(extent.height));
  }
  const glm::mat4 base_view_proj = input.view.projection * input.view.view;
  const glm::mat4 render_view_proj = render_projection * input.view.view;

  const LightDesc &primary_light = world_->PrimaryLight();
  const float light_length = glm::length(primary_light.direction);
  const glm::vec3 light_dir =
      light_length > 0.0F ? primary_light.direction / light_length : glm::vec3(0.0F, 1.0F, 0.0F);
  glm::vec3 shadow_bounds_min(0.0F);
  glm::vec3 shadow_bounds_max(0.0F);
  bool has_shadow_bounds = world_->ComputeWorldBounds(shadow_bounds_min, shadow_bounds_max, true);
  if (!has_shadow_bounds) {
    has_shadow_bounds = world_->ComputeWorldBounds(shadow_bounds_min, shadow_bounds_max, false);
  }
  const ShadowCascades cascades = FitShadowCascades(
      input.view.view, render_projection, input.view.eye, light_dir, input.view.near_plane,
      input.view.far_plane, has_shadow_bounds, shadow_bounds_min, shadow_bounds_max);

  FrameData frame_data{};
  frame_data.viewport_size[0] = static_cast<float>(extent.width);
  frame_data.viewport_size[1] = static_cast<float>(extent.height);
  frame_data.viewport_size[2] = 1.0F / frame_data.viewport_size[0];
  frame_data.viewport_size[3] = 1.0F / frame_data.viewport_size[1];
  frame_data.misc[0] = static_cast<float>(input.time_seconds);
  frame_data.misc[1] = static_cast<float>(frames_presented_);
  frame_data.misc[2] = static_cast<float>(settings.debug.debug_mode);
  frame_data.misc[3] = settings.environment.exposure;
  const bool sky_active = settings.environment.sky_enabled && settings.debug.debug_mode == 0;
  const bool bloom_active = settings.environment.bloom_enabled
                            && settings.environment.bloom_intensity > 0.0F
                            && settings.debug.debug_mode == 0;
  frame_data.post_params[0] = settings.environment.sky_intensity;
  frame_data.post_params[1] = settings.environment.bloom_threshold;
  frame_data.post_params[2] = bloom_active ? settings.environment.bloom_intensity : 0.0F;
  frame_data.post_params[3] = 0.0F;
  const float *clear = settings.environment.clear_color;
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
  frame_data.instance_table = world_->InstanceAddress(frame.slot);
  frame_data.light_table = world_->LightAddress(frame.slot);
  frame_data.light_count = world_->LightCount();
  frame_data.cluster_data = clusters_active ? world_->ClusterAddress(frame.slot) : 0U;
  frame_data.cluster_params[0] = static_cast<float>(cluster_grid.tiles_x);
  frame_data.cluster_params[1] = static_cast<float>(cluster_grid.tiles_y);
  frame_data.cluster_params[2] = static_cast<float>(cluster_grid.slices);
  frame_data.cluster_params[3] = static_cast<float>(cluster_grid.tile_size);
  const glm::mat4 prev_taa_view_proj = taa_history_valid_ ? prev_taa_view_proj_ : glm::mat4(1.0F);
  std::memcpy(frame_data.prev_view_proj, glm::value_ptr(prev_taa_view_proj),
              sizeof(frame_data.prev_view_proj));
  frame_data.taa_params[0] = taa_active && taa_history_valid_ ? 1.0F : 0.0F;
  frame_data.taa_params[1] = std::clamp(settings.quality.taa_blend, 0.01F, 1.0F);
  // Current projection jitter in NDC; the TAA shader adds it back after
  // reprojecting with the previous unjittered view-projection so static
  // pixels map to themselves and accumulate sub-pixel coverage.
  frame_data.taa_params[2] =
      taa_active ? 2.0F * jitter_px.x / static_cast<float>(extent.width) : 0.0F;
  frame_data.taa_params[3] =
      taa_active ? 2.0F * jitter_px.y / static_cast<float>(extent.height) : 0.0F;
  if (!PrepareFrameUniforms(frame.slot, input, render_view_proj, cascades, frame_data)) {
    return Result::kFailure;
  }

  const bool effective_wireframe = settings.debug.wireframe && gbuffer_pass_.WireframeAvailable();
  const bool use_occlusion = settings.quality.occlusion_culling && targets_.HiZAvailable()
                             && hiz_pass_.Available() && !effective_wireframe && world_->Ready()
                             && world_->VisibilityAddress(0) != 0
                             && world_->VisibilityAddress(1) != 0;
  const FrameResources::IndirectSet camera_indirect =
      use_occlusion ? FrameResources::IndirectSet::kOcclusion : FrameResources::IndirectSet::kCull;
  if (!draw_list_.Write(*world_, frame.slot)) {
    vkr::log::Error("failed to upload frame draw buffers");
    return Result::kFailure;
  }
  if (!draw_list_.WriteBuckets(frame_resources_, frame.slot)) {
    vkr::log::Error("failed to upload frame bucket table");
    return Result::kFailure;
  }

  profiler_.BeginFrame(cmd, frame.slot, device_);

  // Build this frame's passes dynamically: skipped passes are simply not
  // added, so conditional inputs (TAA off -> HDR source, debug shadow view)
  // and ping-pong history need no precompiled graph or special-casing.
  using Use = FrameGraph::ResourceUse;
  constexpr VkPipelineStageFlags2 kColorOut = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr VkPipelineStageFlags2 kDepthAtt =
      VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
  constexpr VkPipelineStageFlags2 kFrag = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
  constexpr VkPipelineStageFlags2 kCompute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  constexpr VkAccessFlags2 kColorWrite = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  constexpr VkAccessFlags2 kColorRW =
      VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
  constexpr VkAccessFlags2 kDepthRW = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  constexpr VkAccessFlags2 kDepthWrite = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  constexpr VkAccessFlags2 kSampledRead = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
  constexpr VkAccessFlags2 kStorageWrite = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
  const auto color_use = [&](std::uint32_t res, bool write_only) -> Use {
    return Use{
        .resource = graph_resources_[res],
        .stage = kColorOut,
        .access = write_only ? kColorWrite : kColorRW,
        .layout = VK_IMAGE_LAYOUT_GENERAL,
    };
  };
  const auto sampled_use = [&](std::uint32_t res, VkPipelineStageFlags2 stage = kFrag) -> Use {
    return Use{
        .resource = graph_resources_[res],
        .stage = stage,
        .access = kSampledRead,
        .layout = VK_IMAGE_LAYOUT_GENERAL,
    };
  };

  std::vector<FrameGraph::Pass> passes;
  passes.reserve(20);
  const auto add_pass = [&passes](std::string_view name, std::vector<Use> uses,
                                  std::function<void(VkCommandBuffer)> record) {
    FrameGraph::Pass pass;
    pass.name = name;
    pass.uses = std::move(uses);
    pass.record = std::move(record);
    passes.push_back(std::move(pass));
  };

  const bool shadow_active = settings.quality.shadow_enabled || settings.debug.debug_mode == 6;
  RenderSettings cull_settings = settings;
  cull_settings.quality.shadow_enabled = shadow_active;

  add_pass("cluster", {}, [&](VkCommandBuffer command) {
    if (clusters_active) {
      light_cluster_pass_.Record(command, device_, frame_resources_, frame.slot,
                                 cluster_grid.cluster_count);
      vkw::CmdBufferBarrier(device_, command, world_->ClusterBuffer(frame.slot),
                            vkw::stage::kComputeShader, vkw::access::kShaderStorageWrite,
                            vkw::stage::kFragmentShader, vkw::access::kShaderStorageRead);
    }
    profiler_.Write(command, frame.slot, 0, device_);
  });
  add_pass("cull", {}, [&](VkCommandBuffer command) {
    cull_pass_.RecordFrustum(command, device_, frame_resources_, frame.slot, *world_, draw_list_,
                             cull_settings, !use_occlusion);
    profiler_.Write(command, frame.slot, 1, device_);
  });
  {
    std::vector<Use> uses;
    if (shadow_active) {
      uses.push_back(Use{
          .resource = graph_resources_[kGraphShadow],
          .stage = kDepthAtt,
          .access = kDepthWrite | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
          .layout = VK_IMAGE_LAYOUT_GENERAL,
      });
    }
    add_pass("shadow", std::move(uses), [&](VkCommandBuffer command) {
      if (shadow_active) {
        shadow_pass_.Record(command, device_, frame_resources_, context_.Bindless(), draw_list_,
                            *world_, frame.slot, cascades.light_view_proj);
      }
      profiler_.Write(command, frame.slot, 2, device_);
    });
  }

  const std::uint64_t prev_visibility_address = world_->VisibilityAddress(visibility_parity_);
  const std::uint64_t current_visibility_address =
      world_->VisibilityAddress(visibility_parity_ ^ 1U);
  if (use_occlusion) {
    std::vector<Use> phase1_uses;
    phase1_uses.push_back(color_use(kGraphGBuffer0, true));
    phase1_uses.push_back(color_use(kGraphGBuffer1, true));
    phase1_uses.push_back(color_use(kGraphGBuffer2, true));
    phase1_uses.push_back(color_use(kGraphGBuffer3, true));
    phase1_uses.push_back(Use{
        .resource = graph_resources_[kGraphDepth],
        .stage = kDepthAtt,
        .access = kDepthWrite | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
        .layout = VK_IMAGE_LAYOUT_GENERAL,
    });
    add_pass("gbuffer_phase1", std::move(phase1_uses), [&](VkCommandBuffer command) {
      cull_pass_.RecordPrevious(command, device_, frame_resources_, frame.slot, *world_, draw_list_,
                                prev_visibility_address);
      gbuffer_pass_.Record(command, device_, targets_, frame_resources_, context_.Bindless(),
                           draw_list_, *world_, frame.slot, FrameResources::IndirectSet::kPrevious,
                           false, effective_wireframe);
    });
    add_pass(
        "hiz",
        {sampled_use(kGraphDepth, kCompute), Use{.resource = graph_resources_[kGraphHiZ],
                                                 .stage = kCompute,
                                                 .access = kStorageWrite,
                                                 .layout = VK_IMAGE_LAYOUT_GENERAL}},
        [&](VkCommandBuffer command) { hiz_pass_.Record(command, device_, targets_, extent); });
    add_pass("cull_occlusion", {sampled_use(kGraphHiZ, kCompute)}, [&](VkCommandBuffer command) {
      cull_pass_.RecordOcclusion(command, device_, frame_resources_, frame.slot, *world_,
                                 draw_list_, targets_.HiZView(),
                                 context_.Bindless().DummyNearestSampler(), targets_.HiZMipCount(),
                                 prev_visibility_address, current_visibility_address, true);
      profiler_.Write(command, frame.slot, 3, device_);
    });
    std::vector<Use> phase2_uses;
    phase2_uses.push_back(color_use(kGraphGBuffer0, false));
    phase2_uses.push_back(color_use(kGraphGBuffer1, false));
    phase2_uses.push_back(color_use(kGraphGBuffer2, false));
    phase2_uses.push_back(color_use(kGraphGBuffer3, false));
    phase2_uses.push_back(Use{
        .resource = graph_resources_[kGraphDepth],
        .stage = kDepthAtt,
        .access = kDepthRW,
        .layout = VK_IMAGE_LAYOUT_GENERAL,
    });
    add_pass("gbuffer_phase2", std::move(phase2_uses), [&](VkCommandBuffer command) {
      gbuffer_pass_.Record(command, device_, targets_, frame_resources_, context_.Bindless(),
                           draw_list_, *world_, frame.slot, FrameResources::IndirectSet::kOcclusion,
                           true, effective_wireframe);
      profiler_.Write(command, frame.slot, 4, device_);
    });
  } else {
    add_pass("hiz_skip", {},
             [&](VkCommandBuffer command) { profiler_.Write(command, frame.slot, 3, device_); });
    std::vector<Use> gbuffer_uses;
    gbuffer_uses.push_back(color_use(kGraphGBuffer0, true));
    gbuffer_uses.push_back(color_use(kGraphGBuffer1, true));
    gbuffer_uses.push_back(color_use(kGraphGBuffer2, true));
    gbuffer_uses.push_back(color_use(kGraphGBuffer3, true));
    gbuffer_uses.push_back(Use{
        .resource = graph_resources_[kGraphDepth],
        .stage = kDepthAtt,
        .access = kDepthWrite | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
        .layout = VK_IMAGE_LAYOUT_GENERAL,
    });
    add_pass("gbuffer", std::move(gbuffer_uses), [&](VkCommandBuffer command) {
      gbuffer_pass_.Record(command, device_, targets_, frame_resources_, context_.Bindless(),
                           draw_list_, *world_, frame.slot, FrameResources::IndirectSet::kCull,
                           false, effective_wireframe);
      profiler_.Write(command, frame.slot, 4, device_);
    });
  }

  add_pass("ao",
           {sampled_use(kGraphGBuffer1), sampled_use(kGraphDepth),
            Use{.resource = graph_resources_[kGraphAo],
                .stage = kColorOut,
                .access = kColorWrite,
                .layout = VK_IMAGE_LAYOUT_GENERAL}},
           [&](VkCommandBuffer command) {
             ao_pass_.Record(command, device_, targets_, frame_resources_, context_.Bindless(),
                             frame.slot);
             profiler_.Write(command, frame.slot, 5, device_);
           });

  {
    std::vector<Use> lighting_uses;
    for (std::uint32_t i = 0; i < 4; ++i) {
      lighting_uses.push_back(sampled_use(kGraphGBuffer0 + i));
    }
    lighting_uses.push_back(sampled_use(kGraphDepth));
    lighting_uses.push_back(sampled_use(kGraphShadow));
    lighting_uses.push_back(sampled_use(kGraphAo));
    lighting_uses.push_back(Use{.resource = graph_resources_[kGraphHdr],
                                .stage = kColorOut,
                                .access = kColorWrite,
                                .layout = VK_IMAGE_LAYOUT_GENERAL});
    add_pass("lighting", std::move(lighting_uses), [&](VkCommandBuffer command) {
      lighting_pass_.Record(command, device_, targets_, frame_resources_, context_.Bindless(),
                            shadow_pass_.ArrayView(), shadow_pass_.Sampler(), targets_.AoView(),
                            frame.slot);
    });
  }

  if (sky_active) {
    add_pass("sky",
             {Use{.resource = graph_resources_[kGraphHdr],
                  .stage = kColorOut,
                  .access = kColorRW,
                  .layout = VK_IMAGE_LAYOUT_GENERAL},
              Use{.resource = graph_resources_[kGraphDepth],
                  .stage = kDepthAtt,
                  .access = kDepthRW,
                  .layout = VK_IMAGE_LAYOUT_GENERAL}},
             [&](VkCommandBuffer command) {
               sky_pass_.Record(command, device_, targets_, frame_resources_, context_.Bindless(),
                                frame.slot);
               profiler_.Write(command, frame.slot, 6, device_);
             });
  } else {
    add_pass("lighting_finish", {},
             [&](VkCommandBuffer command) { profiler_.Write(command, frame.slot, 6, device_); });
  }

  add_pass("transparent",
           {Use{.resource = graph_resources_[kGraphHdr],
                .stage = kColorOut,
                .access = kColorRW,
                .layout = VK_IMAGE_LAYOUT_GENERAL},
            Use{.resource = graph_resources_[kGraphDepth],
                .stage = kDepthAtt,
                .access = kDepthRW,
                .layout = VK_IMAGE_LAYOUT_GENERAL},
            sampled_use(kGraphShadow), sampled_use(kGraphAo)},
           [&](VkCommandBuffer command) {
             transparent_pass_.Record(
                 command, device_, targets_, frame_resources_, context_.Bindless(), draw_list_,
                 *world_, shadow_pass_.ArrayView(), shadow_pass_.Sampler(), targets_.AoView(),
                 input.outlines, frame.slot, camera_indirect);
             profiler_.Write(command, frame.slot, 7, device_);
           });

  VkImageView scene_view = targets_.HdrView();
  std::uint32_t scene_resource = kGraphHdr;
  std::uint32_t taa_write_index = 0;
  if (taa_active) {
    taa_write_index = taa_history_index_ ^ 1U;
    const std::uint32_t taa_old = kGraphTaa0 + taa_history_index_;
    const std::uint32_t taa_new = kGraphTaa0 + taa_write_index;
    add_pass("taa",
             {sampled_use(kGraphHdr), sampled_use(kGraphDepth), sampled_use(taa_old),
              Use{.resource = graph_resources_[taa_new],
                  .stage = kColorOut,
                  .access = kColorWrite,
                  .layout = VK_IMAGE_LAYOUT_GENERAL}},
             [&, taa_old, taa_new](VkCommandBuffer command) {
               static_cast<void>(taa_old);
               static_cast<void>(taa_new);
               taa_pass_.Record(command, device_, extent, targets_.HdrView(), targets_.DepthView(),
                                targets_.TaaView(taa_history_index_),
                                targets_.TaaView(taa_write_index), post_sampler_.Handle(),
                                frame_resources_, context_.Bindless(), frame.slot);
             });
    scene_view = targets_.TaaView(taa_write_index);
    scene_resource = kGraphTaa0 + taa_write_index;
  }

  if (bloom_active) {
    std::vector<Use> bloom_uses;
    bloom_uses.push_back(sampled_use(scene_resource));
    for (std::uint32_t i = 0; i < RenderTargets::kBloomMipCount; ++i) {
      bloom_uses.push_back(Use{
          .resource = graph_resources_[kGraphBloom0 + i],
          .stage = kColorOut | kFrag,
          .access = kColorRW | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
          .layout = VK_IMAGE_LAYOUT_GENERAL,
      });
    }
    add_pass("bloom", std::move(bloom_uses), [&, scene_view](VkCommandBuffer command) {
      bloom_pass_.Record(command, device_, targets_, frame_resources_, post_sampler_.Handle(),
                         scene_view, frame.slot);
    });
  }

  add_pass("tonemap",
           {sampled_use(scene_resource), sampled_use(kGraphBloom0), sampled_use(kGraphShadow)},
           [&, scene_view](VkCommandBuffer command) {
             vkw::CmdTransitionSwapchainToGeneral(device_, command,
                                                  frame_loop_.Swapchain().Image());
             tonemap_pass_.Record(command, device_, extent, scene_view, targets_.BloomView(0),
                                  post_sampler_.Handle(), shadow_pass_.ArrayView(),
                                  frame_loop_.Swapchain().ImageView(), frame_resources_,
                                  context_.Bindless(), frame.slot);
             profiler_.Write(command, frame.slot, 8, device_);
           });

  frame_graph_.Execute(cmd, device_, passes);

  // The swapchain is an external resource owned by the presentation engine;
  // its overlay/capture/present synchronization stays outside the frame graph.
  // Tonemap -> overlay: the same swapchain image is read/written by the UI.
  vkw::CmdImageBarrier(device_, cmd, frame_loop_.Swapchain().Image(), VK_IMAGE_ASPECT_COLOR_BIT,
                       VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                       vkw::stage::kColorAttachmentOutput, vkw::access::kColorAttachmentWrite,
                       vkw::stage::kColorAttachmentOutput,
                       vkw::access::kColorAttachmentRead | vkw::access::kColorAttachmentWrite);
  if (input.overlay != nullptr) {
    input.overlay->Record(cmd, device_, extent, frame_loop_.Swapchain().ImageView());
  }

  std::optional<vkw::Buffer> capture_buffer;
  // Delay one-shot captures until the budgeted mesh upload queue has drained
  // so screenshots show the complete scene rather than a partial upload.
  const bool want_capture = settings.debug.capture_screenshot && !world_->HasPendingMeshUploads();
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
  vkw::CmdEndCommandBuffer(device_, cmd);

  const FramePresentResult present =
      frame_loop_.EndFrame(device_, frame, uploader_.Timeline(), world_->TextureUploadValue());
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
  if (taa_active) {
    prev_taa_view_proj_ = base_view_proj;
    taa_history_index_ = taa_write_index;
    taa_history_valid_ = true;
    taa_sample_index_ = (taa_sample_index_ + 1U) % kTaaSampleCount;
  } else {
    taa_history_valid_ = false;
    taa_sample_index_ = 0;
  }
  const double frame_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frame_start)
          .count();
  frame_ms_ema_ = frame_ms_ema_ == 0.0 ? frame_ms : frame_ms_ema_ * 0.9 + frame_ms * 0.1;
  last_frame_ms_ = static_cast<float>(frame_ms);
  if (want_capture) {
    if (capture_buffer.has_value()) {
      capture_.Finish(device_, frame_loop_.Swapchain(), capture_buffer);
    }
    input.settings->debug.capture_screenshot = false;
  }
  CollectGarbage();
  return Result::kPresented;
}

void Renderer::Shutdown() {
  if (device_) {
    device_.WaitIdle();
  }
  capture_ = Capture{};
  draw_list_ = DrawList{};
  profiler_.Shutdown();
  frame_resources_.Shutdown();
  frame_graph_.Reset();
  graph_resources_.fill(FrameGraph::kInvalidResource);
  visibility_parity_ = 0;
  prev_taa_view_proj_ = glm::mat4(1.0F);
  taa_history_index_ = 0;
  taa_sample_index_ = 0;
  taa_history_valid_ = false;
  bloom_pass_.Shutdown();
  taa_pass_.Shutdown();
  tonemap_pass_.Shutdown();
  transparent_pass_.Shutdown();
  sky_pass_.Shutdown();
  lighting_pass_.Shutdown();
  post_sampler_.Reset();
  ao_pass_.Shutdown();
  gbuffer_pass_.Shutdown();
  light_cluster_pass_.Shutdown();
  hiz_pass_.Shutdown();
  shadow_pass_.Shutdown();
  cull_pass_.Shutdown();
  targets_.Destroy();
  frame_loop_.Shutdown();
  layouts_.Shutdown();
  world_ = nullptr;
  initialized_ = false;
}

}  // namespace vkr
