#pragma once

#include <cstddef>
#include <cstdint>

#include "core/MathUtil.hpp"

#include <glm/glm.hpp>

namespace vkr {

// Descriptor binding layout shared by every pipeline (see AGENTS.md):
//   set 0  Frame resources   Camera UBO / Frame Data / Lighting Data
//   set 1  Pass resources    GBuffer[] / depth / shadow map / HDR target
//   set 2  Bindless          sampled images / storage images /
//                            storage buffers / samplers (all arrays)
//   set 3  Material data     material SSBO (runtime array)
//
// The structs below mirror the std140/std430 blocks in the shaders.

// Set 0, binding 0: per-frame camera uniforms.
struct CameraUbo {
  float view_proj[16] = {};
  float inv_view_proj[16] = {};
  float camera_pos[4] = {};
  float proj_params[4] = {};  // near, far, unused, unused
};

// Set 0, binding 1: per-frame miscellaneous data.
struct FrameData {
  float viewport_size[4] = {};  // width, height, 1/width, 1/height
  float misc[4] = {};           // time, frame index, debug mode, exposure
  float clear_color[4] = {};
  std::uint32_t env_indices[4] = {};  // env texture/sampler bindless indices, unused, unused
};

// Set 0, binding 2: directional light + shadow + environment settings.
struct LightingData {
  float light_dir[4] = {};
  float light_color[4] = {};
  float light_view_proj[16] = {};
  float shadow_params[4] = {};  // enabled, texel world size, map size, unused
  float env_params[4] = {};     // x: environment IBL intensity
};

// All three set-0 blocks live in one host buffer per frame slot; the three
// bindings descriptor-point at these sub-ranges. Each sub-range starts at a
// 256-byte boundary (the maximum possible minUniformBufferOffsetAlignment)
// because Vulkan requires uniform buffer descriptor offsets to be aligned
// to that limit, which varies per device.
struct FrameUniforms {
  CameraUbo camera;
  alignas(256) FrameData frame;
  alignas(256) LightingData lighting;
};

static_assert(offsetof(FrameUniforms, camera) == 0);
static_assert(offsetof(FrameUniforms, frame) == 256);
static_assert(offsetof(FrameUniforms, lighting) == 512);
static_assert(sizeof(CameraUbo) == 160);
static_assert(sizeof(FrameData) == 64);
static_assert(sizeof(LightingData) == 128);
static_assert(sizeof(FrameUniforms) == 768);

// Set 0, binding 3: per-draw instance data (one entry per primitive draw).
// The same 128-byte record feeds both draw modes: as SSBO array elements
// indexed by gl_InstanceID (indirect mode, the index travels in each
// argument's firstInstance field) and as instanced vertex attributes
// (direct instanced mode, model/normal columns at locations 4-10, material
// index at location 11).
struct InstanceData {
  glm::mat4 model;
  glm::vec4 normal_col0;
  glm::vec4 normal_col1;
  glm::vec4 normal_col2;
  std::uint32_t material_index = 0;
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

// Set 3, binding 0: one entry per glTF material (std430), indexed by the
// per-draw material index from the instance data / read from the
// GBuffer material-id attachment in the lighting pass.
struct MaterialData {
  float base_color[4] = {};
  float emissive[4] = {};
  float params0[4] = {};                  // metallic, roughness, alpha_cutoff, normal_scale
  float params1[4] = {};                  // dielectric F0 rgb, clearcoat
  float params2[4] = {};                  // clearcoat_roughness, unlit, alpha mode (0/1/2), unused
  std::uint32_t texture_indices[4] = {};  // bindless sampled-image indices (dummies if absent)
  std::uint32_t sampler_indices[4] = {};  // bindless sampler indices, matching the above
  std::uint32_t tex_flags[4] = {};        // base, metalrough, normal, emissive present
};

static_assert(sizeof(MaterialData) == 128);

// Per-draw push constants (vertex stage). The normal matrix columns are
// stored as vec4s so the material index fits the guaranteed 128-byte
// push-constant budget alongside the two transforms.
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
