#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <volk.h>

#include <glm/glm.hpp>

#include "asset/TextureLoader.hpp"

namespace vkr {

class MappedFile;

// Interleaved vertex layout shared by the loader output and the vertex input
// state (48 bytes, no padding).
struct Vertex {
  float position[3] = {0.0F, 0.0F, 0.0F};
  float normal[3] = {0.0F, 1.0F, 0.0F};
  float uv[2] = {0.0F, 0.0F};
  float tangent[4] = {0.0F, 0.0F, 0.0F, 1.0F};
};

static_assert(sizeof(Vertex) == 48);

struct MeshPrimitive {
  std::uint32_t first_index = 0;
  std::uint32_t index_count = 0;
  std::uint32_t first_vertex = 0;
  std::uint32_t vertex_count = 0;
  std::uint32_t material = 0;  // index into ModelData::materials
  float bounds_min[3] = {};
  float bounds_max[3] = {};
  bool has_bounds = false;
  bool excluded_from_fit = false;  // ground-like helper geometry
};

// One mesh: its own triangle-indexed geometry (indices reference this mesh's
// vertices) plus primitive ranges into those arrays.
struct Mesh {
  std::string name;
  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<MeshPrimitive> primitives;
  float bounds_min[3] = {};
  float bounds_max[3] = {};
  bool has_bounds = false;
};

// KHR_lights_punctual light template. Local lights without an explicit glTF
// range use the finite default below so clustered lighting has a bound.
inline constexpr float kDefaultLocalLightRangeMeters = 20.0F;

enum class LightTemplateType : std::uint8_t { kDirectional, kPoint, kSpot };

struct LightTemplate {
  LightTemplateType type = LightTemplateType::kPoint;
  float color[3] = {1.0F, 1.0F, 1.0F};
  float intensity = 1.0F;
  float range = kDefaultLocalLightRangeMeters;
  float inner_angle_deg = 0.0F;
  float outer_angle_deg = 45.0F;
};

// Immutable node template from the asset; Scene instantiates editable copies.
struct NodeTemplate {
  std::string name;
  float translation[3] = {0.0F, 0.0F, 0.0F};
  float rotation[4] = {0.0F, 0.0F, 0.0F, 1.0F};  // quaternion (x, y, z, w)
  float scale[3] = {1.0F, 1.0F, 1.0F};
  std::int32_t parent = -1;
  std::vector<std::int32_t> children;
  std::int32_t mesh = -1;
  std::int32_t light = -1;  // index into ModelData::lights
  bool is_camera = false;
};

enum class AlphaMode : std::uint8_t { kOpaque, kMask, kBlend };

struct Sampler {
  VkFilter mag_filter = VK_FILTER_LINEAR;
  VkFilter min_filter = VK_FILTER_LINEAR;
  VkSamplerMipmapMode mipmap_mode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  VkSamplerAddressMode wrap_s = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  VkSamplerAddressMode wrap_t = VK_SAMPLER_ADDRESS_MODE_REPEAT;
};

// One glTF image as a view of encoded bytes (PNG/KTX2/...). Decoding happens
// in TextureLoader; `mapping` or `owned_bytes` keeps the viewed storage alive.
struct Image {
  std::string name;
  std::span<const std::byte> encoded;
  std::shared_ptr<const MappedFile> mapping;
  std::shared_ptr<const std::vector<std::byte>> owned_bytes;
};

struct Texture {
  std::int32_t image = -1;
  Sampler sampler{};
};

struct Material {
  std::string name;
  float base_color[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  float emissive[3] = {0.0F, 0.0F, 0.0F};
  float metallic = 1.0F;
  float roughness = 1.0F;
  float alpha_cutoff = 0.5F;
  float normal_scale = 1.0F;
  float dielectric_f0[3] = {0.04F, 0.04F, 0.04F};
  float clearcoat = 0.0F;
  float clearcoat_roughness = 0.0F;
  float occlusion_strength = 1.0F;
  AlphaMode alpha_mode = AlphaMode::kOpaque;
  bool double_sided = false;
  bool unlit = false;
  // Indices into ModelData::textures, -1 when absent.
  std::int32_t base_texture = -1;
  std::int32_t metalrough_texture = -1;
  std::int32_t normal_texture = -1;
  std::int32_t emissive_texture = -1;
  std::int32_t occlusion_texture = -1;
};

enum class Interpolation : std::uint8_t { kLinear, kStep, kCubicSpline };

struct AnimationChannel {
  enum class Path : std::uint8_t { kTranslation, kRotation, kScale };
  std::int32_t node = -1;  // index into ModelData::nodes / Scene nodes
  Path path = Path::kTranslation;
  Interpolation interpolation = Interpolation::kLinear;
  std::vector<float> times;
  std::vector<std::array<float, 4>> values;
};

struct Animation {
  std::string name;
  std::vector<AnimationChannel> channels;
  float duration = 0.0F;
};

struct Camera {
  bool valid = false;
  float world_matrix[16] = {};
  float yfov = 0.785398F;
  float znear = 0.1F;
  float zfar = 1000.0F;
};

// Asset-layer model: shared after loading. CPU-side mesh geometry and decoded
// texture payloads are released once handed to GPU upload; metadata (nodes,
// primitives, materials, textures, animations) stays resident.
struct ModelData {
  std::vector<Mesh> meshes;
  std::vector<NodeTemplate> nodes;
  std::vector<Material> materials;
  std::vector<Texture> textures;
  std::vector<Image> images;
  std::vector<Animation> animations;
  std::vector<LightTemplate> lights;
  Camera camera;
  std::int32_t camera_node = -1;
  std::string source_path;
  float bounds_min[3] = {};
  float bounds_max[3] = {};
  float fit_min[3] = {};
  float fit_max[3] = {};
  bool has_bounds = false;
  std::uint32_t skipped_primitives = 0;
  // CPU-decoded textures (parallel to `textures`), produced on the asset load
  // thread so the main thread only performs GPU uploads.
  std::vector<std::unique_ptr<TextureData>> decoded_textures;
};

}  // namespace vkr
