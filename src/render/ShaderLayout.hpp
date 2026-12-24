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
};

static_assert(sizeof(FrameData) == 96);
static_assert(offsetof(FrameData, env2_indices) == 64);
static_assert(offsetof(FrameData, material_table) == 80);
static_assert(offsetof(FrameData, instance_table) == 88);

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
