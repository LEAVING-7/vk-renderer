#pragma once

#include <cstddef>
#include <cstdint>

#include "core/MathUtil.hpp"
#include "gpu/MaterialTable.hpp"

#include <glm/glm.hpp>

namespace vkr {

// Descriptor layout shared by every pipeline:
//   set 0  Frame resources   Camera UBO / Frame Data / Lighting Data (per slot)
//   set 1  Pass resources    push descriptors: GBuffer / depth / shadow / HDR
//   set 2  Bindless          sampled 2D + cube images / samplers (arrays)
// Material data lives in a global SSBO addressed through buffer device
// addresses stored in FrameData; there is no set 3.

struct CameraUbo {
  float view_proj[16] = {};
  float inv_view_proj[16] = {};
  float view[16] = {};
  float camera_pos[4] = {};
  float proj_params[4] = {};  // near, far, unused, unused
};

static_assert(sizeof(CameraUbo) == 224);

struct FrameData {
  float viewport_size[4] = {};         // width, height, 1/width, 1/height
  float misc[4] = {};                  // time, frame index, debug mode, exposure
  float clear_color[4] = {};           // linear clear color
  std::uint32_t env_indices[4] = {};   // prefiltered cube/sampler, irradiance cube/sampler
  std::uint32_t env2_indices[4] = {};  // DFG LUT image/sampler, unused, unused
  std::uint64_t material_table = 0;    // global material table device address
  std::uint64_t instance_table = 0;    // frame slot instance buffer device address
  std::uint64_t light_table = 0;       // frame slot local light buffer device address
  std::uint32_t light_count = 0;       // active point/spot lights in light_table
  std::uint32_t light_pad0 = 0;
  // x: sky intensity, y: bloom threshold, z: bloom intensity (0 = off), w: unused
  float post_params[4] = {};
  // TAA: previous frame's jittered view-projection plus resolve parameters.
  float prev_view_proj[16] = {};
  // x: history valid (0/1), y: current-frame blend weight, z/w: unused
  float taa_params[4] = {};
  std::uint64_t cluster_data = 0;  // frame slot light cluster grid device address
  // x: tiles_x, y: tiles_y, z: depth slices, w: tile size in pixels
  alignas(16) float cluster_params[4] = {};
};

static_assert(sizeof(FrameData) == 240);
static_assert(offsetof(FrameData, env2_indices) == 64);
static_assert(offsetof(FrameData, material_table) == 80);
static_assert(offsetof(FrameData, instance_table) == 88);
static_assert(offsetof(FrameData, light_table) == 96);
static_assert(offsetof(FrameData, light_count) == 104);
static_assert(offsetof(FrameData, post_params) == 112);
static_assert(offsetof(FrameData, prev_view_proj) == 128);
static_assert(offsetof(FrameData, taa_params) == 192);
static_assert(offsetof(FrameData, cluster_data) == 208);
static_assert(offsetof(FrameData, cluster_params) == 224);

// GLSL layout mirror of one local light (point/spot, 64 bytes), addressed by
// buffer device address from FrameData::light_table.
struct GpuLightData {
  float position_range[4] = {};       // xyz world position, w range
  float direction_outer[4] = {};      // xyz emission direction (spot), w cos(outer cone)
  float color_inner[4] = {};          // rgb color * intensity, w cos(inner cone)
  std::uint32_t type_params[4] = {};  // x: 0 point, 1 spot
};

static_assert(sizeof(GpuLightData) == 64);
static_assert(offsetof(GpuLightData, direction_outer) == 16);
static_assert(offsetof(GpuLightData, color_inner) == 32);
static_assert(offsetof(GpuLightData, type_params) == 48);

struct LightingData {
  float light_dir[4] = {};
  float light_color[4] = {};
  float light_view_proj[3][16] = {};
  float shadow_params[4] = {};   // enabled, unused, map size, cascade count
  float cascade_splits[4] = {};  // far view-space depth for cascades 0..2
  float cascade_texel[4] = {};   // world texel size for cascades 0..2
  float env_params[4] = {};      // x: env intensity, y: prefilter max mip
};

static_assert(sizeof(LightingData) == 288);
static_assert(offsetof(LightingData, light_view_proj) == 32);
static_assert(offsetof(LightingData, shadow_params) == 224);
static_assert(offsetof(LightingData, cascade_splits) == 240);
static_assert(offsetof(LightingData, cascade_texel) == 256);
static_assert(offsetof(LightingData, env_params) == 272);

struct FrameUniforms {
  CameraUbo camera;
  alignas(256) FrameData frame;
  alignas(256) LightingData lighting;
};

static_assert(offsetof(FrameUniforms, camera) == 0);
static_assert(offsetof(FrameUniforms, frame) == 256);
static_assert(offsetof(FrameUniforms, lighting) == 512);
static_assert(sizeof(FrameUniforms) == 1024);

// Set 0, per-draw instance data (one entry per primitive draw), addressed by
// buffer device address from FrameData::instance_table and indexed by
// gl_InstanceIndex (indirect argument firstInstance).
struct InstanceData {
  glm::mat4 model;
  glm::vec4 normal_col0;
  glm::vec4 normal_col1;
  glm::vec4 normal_col2;
  std::uint32_t material_index = 0;  // index into the global material table
  std::uint32_t pad0 = 0;
  std::uint32_t pad1 = 0;
  std::uint32_t pad2 = 0;
};

static_assert(sizeof(InstanceData) == 128);
static_assert(offsetof(InstanceData, normal_col0) == 64);
static_assert(offsetof(InstanceData, material_index) == 112);

// Per-draw GPU culling metadata (one entry per DrawList item, same order as
// InstanceData). Address is passed to the culling compute shaders through
// push constants; the sphere drives frustum tests and the tight world AABB
// projects to conservative Hi-Z screen/depth bounds.
struct CullItem {
  glm::vec4 center_radius{};  // world-space bounding sphere center xyz + radius
  glm::vec4 bounds_min{};     // world-space AABB minimum xyz (w unused)
  glm::vec4 bounds_max{};     // world-space AABB maximum xyz (w unused)
  std::uint32_t index_count = 0;
  std::uint32_t first_index = 0;
  std::uint32_t category = 0;      // DrawCategory
  std::uint32_t local_index = 0;   // position inside category (ordered transparent list)
  std::uint32_t flags = 0;         // bit0: no bounds (always keep), bit1: inactive
  std::int32_t vertex_offset = 0;  // mesh vertex offset inside the shared arena
  std::uint32_t pad1 = 0;
  std::uint32_t pad2 = 0;
};

static_assert(sizeof(CullItem) == 80);
static_assert(offsetof(CullItem, bounds_min) == 16);
static_assert(offsetof(CullItem, bounds_max) == 32);
static_assert(offsetof(CullItem, index_count) == 48);
static_assert(offsetof(CullItem, first_index) == 52);
static_assert(offsetof(CullItem, category) == 56);
static_assert(offsetof(CullItem, local_index) == 60);
static_assert(offsetof(CullItem, flags) == 64);
static_assert(offsetof(CullItem, vertex_offset) == 68);

inline constexpr std::uint32_t kCullFlagNoBounds = 1U;
inline constexpr std::uint32_t kCullFlagInactive = 2U;
inline constexpr std::uint32_t kCullFlagNoShadowCast = 4U;  // helper/ground geometry

inline auto MakeInstanceData(const glm::mat4 &world, std::uint32_t material_index) -> InstanceData {
  const glm::mat4 normal = NormalMatrix(world);
  return InstanceData{
      .model = world,
      .normal_col0 = glm::vec4(normal[0]),
      .normal_col1 = glm::vec4(normal[1]),
      .normal_col2 = glm::vec4(normal[2]),
      .material_index = material_index,
  };
}

// Per-draw push constants (vertex stage) for the selection highlight path.
struct PushConstants {
  glm::mat4 model;
  glm::vec4 normal_col0;
  glm::vec4 normal_col1;
  glm::vec4 normal_col2;
  std::uint32_t material_index = 0;
  std::uint32_t pad0 = 0;
  std::uint32_t pad1 = 0;
  std::uint32_t pad2 = 0;
};

static_assert(sizeof(PushConstants) == 128);
static_assert(offsetof(PushConstants, material_index) == 112);

inline auto MakePushConstants(const glm::mat4 &world, std::uint32_t material_index)
    -> PushConstants {
  const glm::mat4 normal = NormalMatrix(world);
  return PushConstants{
      .model = world,
      .normal_col0 = glm::vec4(normal[0]),
      .normal_col1 = glm::vec4(normal[1]),
      .normal_col2 = glm::vec4(normal[2]),
      .material_index = material_index,
  };
}

}  // namespace vkr
