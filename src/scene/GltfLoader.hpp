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

namespace vkr {

class MappedFile;

// Interleaved vertex layout shared by the loader output and the renderer's
// vertex input state (48 bytes, no padding).
struct GltfVertex {
  float position[3] = {0.0F, 0.0F, 0.0F};
  float normal[3] = {0.0F, 1.0F, 0.0F};
  float uv[2] = {0.0F, 0.0F};
  float tangent[4] = {0.0F, 0.0F, 0.0F, 1.0F};
};

static_assert(sizeof(GltfVertex) == 48);

struct GltfMeshPrimitive {
  std::uint32_t first_index = 0;
  std::uint32_t index_count = 0;
  std::uint32_t first_vertex = 0;
  std::uint32_t vertex_count = 0;
  // Always valid after loading: primitives without a material reference the
  // appended default material.
  std::uint32_t material = 0;
};

// One glTF mesh as triangle ranges into the scene's shared vertex/index
// buffers. Vertices stay in mesh-local space; the owning node's world matrix
// (computed by the renderer) places them, so transforms remain editable.
struct GltfMesh {
  std::string name;
  std::vector<GltfMeshPrimitive> primitives;
  // Mesh-local axis-aligned bounds over all converted vertices (for
  // per-instance frustum culling; the renderer transforms the implied
  // bounding sphere into world space per node). Valid when has_bounds.
  float bounds_min[3] = {};
  float bounds_max[3] = {};
  bool has_bounds = false;
};

// One scene-graph node. `translation`/`rotation` (x, y, z, w)/`scale` are the
// editable local TRS; the `initial_*` copies keep the as-loaded values for
// reset. `parent` is -1 for roots; parents always precede their children in
// `GltfScene::nodes` (preorder), so world matrices can be built in index
// order. `visible` is editor state (not from the file): invisible nodes and
// their subtrees are skipped by the renderer. Plain float arrays keep this
// header free of math-library types (the renderer converts with GLM).
struct GltfSceneNode {
  std::string name;
  float translation[3] = {0.0F, 0.0F, 0.0F};
  float rotation[4] = {0.0F, 0.0F, 0.0F, 1.0F};  // quaternion (x, y, z, w)
  float scale[3] = {1.0F, 1.0F, 1.0F};
  float initial_translation[3] = {0.0F, 0.0F, 0.0F};
  float initial_rotation[4] = {0.0F, 0.0F, 0.0F, 1.0F};
  float initial_scale[3] = {1.0F, 1.0F, 1.0F};
  std::int32_t parent = -1;
  std::vector<std::int32_t> children;
  std::int32_t mesh = -1;  // index into GltfScene::meshes, -1 = none
  bool is_camera = false;
  bool visible = true;
};

enum class GltfAlphaMode : std::uint8_t { kOpaque, kMask, kBlend };

// Sampler parameters mapped to Vulkan enums at load time.
struct GltfSampler {
  VkFilter mag_filter = VK_FILTER_LINEAR;
  VkFilter min_filter = VK_FILTER_LINEAR;
  VkSamplerMipmapMode mipmap_mode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  VkSamplerAddressMode wrap_s = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  VkSamplerAddressMode wrap_t = VK_SAMPLER_ADDRESS_MODE_REPEAT;
};

// One glTF image as a view of encoded bytes (PNG/KTX2/...). Decoding happens
// in TextureLoader; `encoded` is empty when the source could not be read.
// `mapping` or `owned_bytes` keeps the viewed storage alive without copying
// the image payload.
struct GltfImage {
  std::string name;
  std::span<const std::byte> encoded;
  std::shared_ptr<const MappedFile> mapping;
  std::shared_ptr<const std::vector<std::byte>> owned_bytes;
};

struct GltfTexture {
  std::int32_t image = -1;
  GltfSampler sampler{};
};

struct GltfMaterial {
  std::string name;
  float base_color[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  float emissive[3] = {0.0F, 0.0F, 0.0F};
  float metallic = 1.0F;
  float roughness = 1.0F;
  float alpha_cutoff = 0.5F;
  float normal_scale = 1.0F;
  // Dielectric F0 (KHR_materials_specular when present, otherwise derived
  // from KHR_materials_ior with the 1.5 default).
  float dielectric_f0[3] = {0.04F, 0.04F, 0.04F};
  float clearcoat = 0.0F;
  float clearcoat_roughness = 0.0F;
  GltfAlphaMode alpha_mode = GltfAlphaMode::kOpaque;
  bool double_sided = false;
  bool unlit = false;
  // Indices into GltfScene::textures, -1 when the material has no texture in
  // that slot. Only TEXCOORD_0 views are used by the renderer.
  std::int32_t base_texture = -1;
  std::int32_t metalrough_texture = -1;
  std::int32_t normal_texture = -1;
  std::int32_t emissive_texture = -1;
};

enum class GltfInterpolation : std::uint8_t { kLinear, kStep, kCubicSpline };

// One animation channel driving a node's local TRS component. `values` holds
// per-key components (translation/scale: xyz in xyzw slots, rotation:
// quaternion xyzw); cubic splines store (in-tangent, value, out-tangent)
// triples per key, matching the glTF layout.
struct GltfAnimationChannel {
  enum class Path : std::uint8_t { kTranslation, kRotation, kScale };
  std::int32_t node = -1;  // index into GltfScene::nodes
  Path path = Path::kTranslation;
  GltfInterpolation interpolation = GltfInterpolation::kLinear;
  std::vector<float> times;
  std::vector<std::array<float, 4>> values;
};

struct GltfAnimation {
  std::string name;
  std::vector<GltfAnimationChannel> channels;
  float duration = 0.0F;  // latest key time across channels
};

struct GltfCamera {
  bool valid = false;
  // Column-major world matrix of the first camera node in the default scene.
  float world_matrix[16] = {};
  float yfov = 0.785398F;
  float znear = 0.1F;
  float zfar = 1000.0F;
};

struct GltfScene {
  // Mesh-local vertex data (node transforms are applied by the renderer).
  std::vector<GltfVertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<GltfMesh> meshes;
  std::vector<GltfSceneNode> nodes;
  std::vector<GltfMaterial> materials;
  std::vector<GltfTexture> textures;
  std::vector<GltfImage> images;
  std::vector<GltfAnimation> animations;
  GltfCamera camera;
  // Node index that provided `camera`, or -1 when the scene has no camera.
  std::int32_t camera_node = -1;
  std::string source_path;
  // Scene bounds over world-transformed vertex positions (computed at load).
  // `fit_*` excludes primitives whose mesh or material name contains
  // "ground" (huge ground planes would otherwise dominate camera fitting);
  // it falls back to `bounds_*` when every primitive is excluded.
  float bounds_min[3] = {};
  float bounds_max[3] = {};
  float fit_min[3] = {};
  float fit_max[3] = {};
  bool has_bounds = false;
  std::uint32_t skipped_primitives = 0;
};

// Local TRS matrix of a scene node (T * R * S), shared by the renderer's
// world-matrix computation and the debug UI's inspector.
auto NodeLocalMatrix(const GltfSceneNode &node) -> glm::mat4;

// Loads a .gltf/.glb scene with cgltf: the node hierarchy is preserved with
// editable local TRS per node (vertices stay in mesh-local space; skinning
// and morph targets are ignored), materials/textures/samplers are resolved,
// the first scene camera is kept, and each image's encoded bytes are copied
// out (embedded buffer views inline, external URIs read relative to the
// glTF file). Non-triangle primitives are skipped and counted in
// `skipped_primitives`. Returns nullptr (after reporting through
// vkr::log::Error) when parsing fails.
auto LoadGltfScene(const std::string &path) -> std::unique_ptr<GltfScene>;

}  // namespace vkr
