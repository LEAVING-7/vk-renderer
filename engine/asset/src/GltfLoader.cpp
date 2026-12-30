#define CGLTF_IMPLEMENTATION
#include "asset/GltfLoader.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "core/Log.hpp"
#include "platform/FileMapping.hpp"

#include <cgltf.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace vkr {
namespace {

using Mat4 = glm::mat4;  // column-major, matches glTF node matrices

auto MatIdentity() -> Mat4 { return glm::mat4(1.0F); }

// Returns a * b (b applied first to column vectors).
auto MatMultiply(const Mat4 &a, const Mat4 &b) -> Mat4 { return a * b; }

auto MatFromTRS(const cgltf_node &node) -> Mat4 {
  if (node.has_matrix) {
    Mat4 result{};
    std::memcpy(glm::value_ptr(result), node.matrix, sizeof(result));
    return result;
  }
  // cgltf stores the quaternion as (x, y, z, w); glm::quat takes (w, x, y, z).
  const glm::quat rotation(node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]);
  return glm::translate(glm::mat4(1.0F),
                        glm::vec3(node.translation[0], node.translation[1], node.translation[2]))
         * glm::mat4_cast(rotation)
         * glm::scale(glm::mat4(1.0F), glm::vec3(node.scale[0], node.scale[1], node.scale[2]));
}

auto TransformPoint(const Mat4 &m, const float in[3], float out[3]) -> void {
  const glm::vec4 transformed = m * glm::vec4(in[0], in[1], in[2], 1.0F);
  out[0] = transformed.x;
  out[1] = transformed.y;
  out[2] = transformed.z;
}

auto ContainsInsensitive(std::string_view text, std::string_view needle) -> bool {
  if (needle.size() > text.size()) {
    return false;
  }
  const auto lower = [](char ch) -> char {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  };
  for (std::size_t i = 0; i + needle.size() <= text.size(); ++i) {
    bool match = true;
    for (std::size_t j = 0; j < needle.size(); ++j) {
      if (lower(text[i + j]) != lower(needle[j])) {
        match = false;
        break;
      }
    }
    if (match) {
      return true;
    }
  }
  return false;
}

auto DirectoryOf(const std::string &path) -> std::string {
  const std::size_t slash = path.find_last_of("/\\");
  return (slash == std::string::npos) ? std::string{} : path.substr(0, slash + 1);
}

// Tracks mmap'd files for one loader call. cgltf's custom file callbacks hand
// out mapped views and release is a no-op: cgltf buffers and Image views
// stay valid until the pool is destroyed (images also own their mapping).
class MappingPool final {
 public:
  auto Open(const std::string &path) -> std::shared_ptr<const MappedFile> {
    auto mapping = MappedFile::Open(path);
    if (mapping) {
      mappings_.push_back(mapping);
    }
    return mapping;
  }

  [[nodiscard]]
  auto FindContaining(const std::byte *data, std::size_t size)
      -> std::shared_ptr<const MappedFile> {
    const auto begin = reinterpret_cast<std::uintptr_t>(data);
    const auto end = begin + size;
    for (const auto &mapping : mappings_) {
      const auto bytes = mapping->Bytes();
      const auto mapping_begin = reinterpret_cast<std::uintptr_t>(bytes.data());
      const auto mapping_end = mapping_begin + bytes.size();
      if (begin >= mapping_begin && end <= mapping_end) {
        return mapping;
      }
    }
    return nullptr;
  }

 private:
  std::vector<std::shared_ptr<const MappedFile>> mappings_;
};

auto MapFileRead(const cgltf_memory_options * /*memory_options*/,
                 const cgltf_file_options *file_options, const char *path, cgltf_size *size,
                 void **data) -> cgltf_result {
  auto *pool =
      static_cast<MappingPool *>(file_options != nullptr ? file_options->user_data : nullptr);
  auto mapping = pool != nullptr ? pool->Open(path) : MappedFile::Open(path);
  if (!mapping) {
    return cgltf_result_file_not_found;
  }
  const auto bytes = mapping->Bytes();
  *data = const_cast<std::byte *>(bytes.data());
  if (size != nullptr) {
    *size = static_cast<cgltf_size>(bytes.size());
  }
  return cgltf_result_success;
}

void MapFileRelease(const cgltf_memory_options * /*memory_options*/,
                    const cgltf_file_options * /*file_options*/, void * /*data*/,
                    cgltf_size /*size*/) {
  // MappingPool owns the mapped pages; cgltf only borrows the view.
}

auto MapWrap(cgltf_wrap_mode mode) -> VkSamplerAddressMode {
  switch (mode) {
    case cgltf_wrap_mode_mirrored_repeat:
      return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case cgltf_wrap_mode_clamp_to_edge:
      return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case cgltf_wrap_mode_repeat:
    default:
      return VK_SAMPLER_ADDRESS_MODE_REPEAT;
  }
}

auto MapMagFilter(cgltf_filter_type filter) -> VkFilter {
  return filter == cgltf_filter_type_nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
}

auto MapMinFilter(cgltf_filter_type filter) -> VkFilter {
  switch (filter) {
    case cgltf_filter_type_nearest:
    case cgltf_filter_type_nearest_mipmap_nearest:
      return VK_FILTER_NEAREST;
    case cgltf_filter_type_nearest_mipmap_linear:
      return VK_FILTER_NEAREST;
    case cgltf_filter_type_linear_mipmap_nearest:
    case cgltf_filter_type_linear_mipmap_linear:
    case cgltf_filter_type_linear:
    case cgltf_filter_type_undefined:
    default:
      return VK_FILTER_LINEAR;
  }
}

auto MapMinMipmapMode(cgltf_filter_type filter) -> VkSamplerMipmapMode {
  switch (filter) {
    case cgltf_filter_type_nearest:
    case cgltf_filter_type_linear:
      return VK_SAMPLER_MIPMAP_MODE_NEAREST;
    case cgltf_filter_type_nearest_mipmap_nearest:
    case cgltf_filter_type_linear_mipmap_nearest:
      return VK_SAMPLER_MIPMAP_MODE_NEAREST;
    case cgltf_filter_type_nearest_mipmap_linear:
    case cgltf_filter_type_linear_mipmap_linear:
    case cgltf_filter_type_undefined:
    default:
      return VK_SAMPLER_MIPMAP_MODE_LINEAR;
  }
}

auto FindAttribute(const cgltf_primitive &primitive, const char *name, cgltf_attribute_type type)
    -> cgltf_accessor * {
  for (cgltf_size i = 0; i < primitive.attributes_count; ++i) {
    const cgltf_attribute &attribute = primitive.attributes[i];
    if (attribute.type == type && std::strcmp(attribute.name, name) == 0) {
      return attribute.data;
    }
  }
  return nullptr;
}

auto BoundsInclude(float bounds_min[3], float bounds_max[3], const float point[3]) -> void {
  for (int axis = 0; axis < 3; ++axis) {
    bounds_min[axis] = std::min(bounds_min[axis], point[axis]);
    bounds_max[axis] = std::max(bounds_max[axis], point[axis]);
  }
}

struct SceneBuilder {
  ModelData &scene;
  const cgltf_data &data;
  bool fit_started = false;
  std::vector<const cgltf_mesh *> mesh_sources{};
  std::vector<const cgltf_node *> node_sources{};
  std::vector<char> visited{};

  auto TextureIndex(const cgltf_texture_view &view) const -> std::int32_t {
    if (view.texture == nullptr) {
      return -1;
    }
    return static_cast<std::int32_t>(view.texture - data.textures);
  }

  void AddBoundsPoint(const float point[3], bool excluded_from_fit) {
    if (!scene.has_bounds) {
      std::memcpy(scene.bounds_min, point, sizeof(scene.bounds_min));
      std::memcpy(scene.bounds_max, point, sizeof(scene.bounds_max));
      scene.has_bounds = true;
    }
    BoundsInclude(scene.bounds_min, scene.bounds_max, point);
    if (!excluded_from_fit) {
      if (!fit_started) {
        std::memcpy(scene.fit_min, point, sizeof(scene.fit_min));
        std::memcpy(scene.fit_max, point, sizeof(scene.fit_max));
        fit_started = true;
      } else {
        BoundsInclude(scene.fit_min, scene.fit_max, point);
      }
    }
  }

  // Converts a cgltf mesh once into mesh-local vertices appended to the
  // shared buffers (nodes referencing the same mesh share the result).
  auto ConvertMesh(const cgltf_mesh &mesh) -> std::int32_t {
    for (std::size_t i = 0; i < mesh_sources.size(); ++i) {
      if (mesh_sources[i] == &mesh) {
        return static_cast<std::int32_t>(i);
      }
    }
    const std::int32_t mesh_index = static_cast<std::int32_t>(scene.meshes.size());
    mesh_sources.push_back(&mesh);
    Mesh out;
    out.name = mesh.name != nullptr ? mesh.name : "";
    for (cgltf_size p = 0; p < mesh.primitives_count; ++p) {
      const cgltf_primitive &primitive = mesh.primitives[p];
      if (primitive.type != cgltf_primitive_type_triangles) {
        ++scene.skipped_primitives;
        continue;
      }
      cgltf_accessor *position =
          FindAttribute(primitive, "POSITION", cgltf_attribute_type_position);
      if (position == nullptr) {
        ++scene.skipped_primitives;
        continue;
      }
      cgltf_accessor *normal = FindAttribute(primitive, "NORMAL", cgltf_attribute_type_normal);
      cgltf_accessor *uv = FindAttribute(primitive, "TEXCOORD_0", cgltf_attribute_type_texcoord);
      cgltf_accessor *tangent = FindAttribute(primitive, "TANGENT", cgltf_attribute_type_tangent);

      MeshPrimitive record;
      record.first_vertex = static_cast<std::uint32_t>(out.vertices.size());
      record.first_index = static_cast<std::uint32_t>(out.indices.size());
      record.vertex_count = static_cast<std::uint32_t>(position->count);
      // Patched to the appended default material after all conversion.
      record.material = primitive.material != nullptr
                            ? static_cast<std::uint32_t>(primitive.material - data.materials)
                            : UINT32_MAX;
      const std::string_view material_name =
          primitive.material != nullptr && primitive.material->name != nullptr
              ? std::string_view(primitive.material->name)
              : std::string_view{};
      record.excluded_from_fit =
          ContainsInsensitive(out.name, "ground") || ContainsInsensitive(material_name, "ground");
      out.vertices.reserve(out.vertices.size() + position->count);
      for (cgltf_size i = 0; i < position->count; ++i) {
        Vertex vertex{};
        cgltf_float raw[4] = {};
        if (cgltf_accessor_read_float(position, i, raw, 3) != 0) {
          std::memcpy(vertex.position, raw, sizeof(vertex.position));
        }
        if (normal != nullptr && cgltf_accessor_read_float(normal, i, raw, 3) != 0) {
          std::memcpy(vertex.normal, raw, sizeof(vertex.normal));
        }
        if (uv != nullptr && cgltf_accessor_read_float(uv, i, raw, 2) != 0) {
          vertex.uv[0] = raw[0];
          vertex.uv[1] = raw[1];
        }
        if (tangent != nullptr && cgltf_accessor_read_float(tangent, i, raw, 4) != 0) {
          std::memcpy(vertex.tangent, raw, sizeof(vertex.tangent));
        } else {
          vertex.tangent[3] = 1.0F;
        }
        if (!record.has_bounds) {
          std::memcpy(record.bounds_min, vertex.position, sizeof(record.bounds_min));
          std::memcpy(record.bounds_max, vertex.position, sizeof(record.bounds_max));
          record.has_bounds = true;
        } else {
          BoundsInclude(record.bounds_min, record.bounds_max, vertex.position);
        }
        if (!out.has_bounds) {
          std::memcpy(out.bounds_min, vertex.position, sizeof(out.bounds_min));
          std::memcpy(out.bounds_max, vertex.position, sizeof(out.bounds_max));
          out.has_bounds = true;
        } else {
          BoundsInclude(out.bounds_min, out.bounds_max, vertex.position);
        }
        out.vertices.push_back(vertex);
      }
      const cgltf_size index_count =
          primitive.indices != nullptr ? primitive.indices->count : position->count;
      out.indices.reserve(out.indices.size() + index_count);
      for (cgltf_size i = 0; i < index_count; ++i) {
        const std::uint64_t raw_index =
            primitive.indices != nullptr ? cgltf_accessor_read_index(primitive.indices, i) : i;
        out.indices.push_back(record.first_vertex + static_cast<std::uint32_t>(raw_index));
      }
      record.index_count = static_cast<std::uint32_t>(index_count);
      out.primitives.push_back(record);
    }
    scene.meshes.push_back(std::move(out));
    return mesh_index;
  }

  void WalkNode(const cgltf_node &node, std::int32_t parent_index, const Mat4 &parent_world) {
    visited[static_cast<std::size_t>(&node - data.nodes)] = 1;
    const Mat4 local = MatFromTRS(node);
    const Mat4 world = MatMultiply(parent_world, local);
    const std::int32_t node_index = static_cast<std::int32_t>(scene.nodes.size());

    NodeTemplate out;
    out.name = node.name != nullptr ? node.name : "";
    out.parent = parent_index;
    out.is_camera = node.camera != nullptr;
    if (node.has_matrix) {
      // Extract TRS from the affine matrix so matrix nodes are editable like
      // the rest (shear is dropped; negative determinant folds into scale.x).
      glm::vec3 col0(local[0]);
      glm::vec3 col1(local[1]);
      glm::vec3 col2(local[2]);
      float scale_x = glm::length(col0);
      float scale_y = glm::length(col1);
      float scale_z = glm::length(col2);
      if (scale_x > 0.0F) {
        col0 /= scale_x;
      }
      if (scale_y > 0.0F) {
        col1 /= scale_y;
      }
      if (scale_z > 0.0F) {
        col2 /= scale_z;
      }
      glm::mat3 rotation_matrix(col0, col1, col2);
      if (glm::determinant(rotation_matrix) < 0.0F) {
        rotation_matrix[0] = -rotation_matrix[0];
        scale_x = -scale_x;
      }
      const glm::quat rotation = glm::quat_cast(rotation_matrix);
      const glm::vec3 translation(local[3]);
      std::memcpy(out.translation, glm::value_ptr(translation), sizeof(out.translation));
      out.rotation[0] = rotation.x;
      out.rotation[1] = rotation.y;
      out.rotation[2] = rotation.z;
      out.rotation[3] = rotation.w;
      out.scale[0] = scale_x;
      out.scale[1] = scale_y;
      out.scale[2] = scale_z;
    } else {
      std::memcpy(out.translation, node.translation, sizeof(out.translation));
      std::memcpy(out.rotation, node.rotation, sizeof(out.rotation));
      std::memcpy(out.scale, node.scale, sizeof(out.scale));
    }
    if (node.mesh != nullptr) {
      out.mesh = ConvertMesh(*node.mesh);
    }
    if (node.light != nullptr) {
      const cgltf_light &source = *node.light;
      LightTemplate light;
      bool supported = true;
      switch (source.type) {
        case cgltf_light_type_directional:
          light.type = LightTemplateType::kDirectional;
          break;
        case cgltf_light_type_point:
          light.type = LightTemplateType::kPoint;
          break;
        case cgltf_light_type_spot:
          light.type = LightTemplateType::kSpot;
          break;
        default:
          supported = false;
          break;
      }
      if (supported) {
        std::memcpy(light.color, source.color, sizeof(light.color));
        light.intensity = source.intensity;
        // KHR_lights_punctual omits range for non-cutoff lights; the engine's
        // local light path requires a finite bound.
        light.range = source.range > 0.0F ? source.range : kDefaultLocalLightRangeMeters;
        constexpr float kRadToDeg = 57.29577951308232F;
        light.inner_angle_deg = source.spot_inner_cone_angle * kRadToDeg;
        light.outer_angle_deg = source.spot_outer_cone_angle * kRadToDeg;
        out.light = static_cast<std::int32_t>(scene.lights.size());
        scene.lights.push_back(light);
      }
    }
    scene.nodes.push_back(std::move(out));
    node_sources.push_back(&node);
    if (parent_index >= 0) {
      scene.nodes[static_cast<std::size_t>(parent_index)].children.push_back(node_index);
    }

    if (node.camera != nullptr && scene.camera_node < 0) {
      scene.camera_node = node_index;
      scene.camera.valid = true;
      std::memcpy(scene.camera.world_matrix, glm::value_ptr(world), sizeof(world));
      if (node.camera->type == cgltf_camera_type_perspective) {
        const cgltf_camera_perspective &perspective = node.camera->data.perspective;
        scene.camera.yfov = perspective.yfov;
        scene.camera.znear = perspective.znear;
        scene.camera.zfar = perspective.has_zfar ? perspective.zfar : 10000.0F;
      } else if (node.camera->type == cgltf_camera_type_orthographic) {
        // Best-effort perspective equivalent: renderer stays perspective-only.
        const cgltf_camera_orthographic &ortho = node.camera->data.orthographic;
        scene.camera.yfov = 2.0F * std::atan2(ortho.ymag, std::max(ortho.znear, 0.01F));
        scene.camera.znear = ortho.znear;
        scene.camera.zfar = ortho.zfar;
      }
    }

    // World-space bounds for this occurrence (shared meshes included).
    const NodeTemplate &self = scene.nodes[static_cast<std::size_t>(node_index)];
    if (self.mesh >= 0) {
      const Mesh &mesh = scene.meshes[static_cast<std::size_t>(self.mesh)];
      for (const MeshPrimitive &primitive : mesh.primitives) {
        const bool excluded_from_fit = primitive.excluded_from_fit;
        for (std::uint32_t v = 0; v < primitive.vertex_count; ++v) {
          const Vertex &vertex = mesh.vertices[primitive.first_vertex + v];
          float world_position[3] = {};
          TransformPoint(world, vertex.position, world_position);
          AddBoundsPoint(world_position, excluded_from_fit);
        }
      }
    }

    for (cgltf_size i = 0; i < node.children_count; ++i) {
      WalkNode(*node.children[i], node_index, world);
    }
  }
};

auto ConvertMaterial(const cgltf_material &material, const SceneBuilder &builder) -> Material {
  Material out;
  out.name = material.name != nullptr ? material.name : "";
  out.double_sided = material.double_sided != 0;
  out.unlit = material.unlit != 0;
  out.alpha_cutoff = material.alpha_cutoff;
  if (material.has_pbr_metallic_roughness) {
    const cgltf_pbr_metallic_roughness &pbr = material.pbr_metallic_roughness;
    std::memcpy(out.base_color, pbr.base_color_factor, sizeof(out.base_color));
    out.metallic = pbr.metallic_factor;
    out.roughness = pbr.roughness_factor;
    out.base_texture = builder.TextureIndex(pbr.base_color_texture);
    out.metalrough_texture = builder.TextureIndex(pbr.metallic_roughness_texture);
  }
  std::memcpy(out.emissive, material.emissive_factor, sizeof(out.emissive));
  if (material.has_emissive_strength) {
    const float strength = material.emissive_strength.emissive_strength;
    out.emissive[0] *= strength;
    out.emissive[1] *= strength;
    out.emissive[2] *= strength;
  }
  out.emissive_texture = builder.TextureIndex(material.emissive_texture);
  out.normal_texture = builder.TextureIndex(material.normal_texture);
  out.normal_scale = material.normal_texture.scale > 0.0F ? material.normal_texture.scale : 1.0F;
  out.occlusion_texture = builder.TextureIndex(material.occlusion_texture);
  out.occlusion_strength =
      material.occlusion_texture.texture != nullptr ? material.occlusion_texture.scale : 1.0F;
  switch (material.alpha_mode) {
    case cgltf_alpha_mode_mask:
      out.alpha_mode = AlphaMode::kMask;
      break;
    case cgltf_alpha_mode_blend:
      out.alpha_mode = AlphaMode::kBlend;
      break;
    case cgltf_alpha_mode_opaque:
    default:
      out.alpha_mode = AlphaMode::kOpaque;
      break;
  }
  if (material.has_clearcoat) {
    out.clearcoat = material.clearcoat.clearcoat_factor;
    out.clearcoat_roughness = material.clearcoat.clearcoat_roughness_factor;
  }
  if (material.has_specular) {
    const float factor = material.specular.specular_factor;
    for (int channel = 0; channel < 3; ++channel) {
      out.dielectric_f0[channel] =
          0.04F * factor * material.specular.specular_color_factor[channel];
    }
  } else if (material.has_ior) {
    const float ior = material.ior.ior;
    const float f0 = (ior - 1.0F) / (ior + 1.0F);
    out.dielectric_f0[0] = out.dielectric_f0[1] = out.dielectric_f0[2] = f0 * f0;
  }
  // Transmission needs a refraction pass the renderer does not have; render
  // strongly transmissive opaque materials as faint blends instead of solid
  // occluders (e.g. window glass in the extended vintage-car variant).
  if (material.has_transmission && material.transmission.transmission_factor >= 0.9F
      && out.alpha_mode == AlphaMode::kOpaque) {
    out.alpha_mode = AlphaMode::kBlend;
    out.base_color[3] *= 0.35F;
  }
  return out;
}

}  // namespace

auto LoadModelData(const std::string &path) -> std::unique_ptr<ModelData> {
  MappingPool mappings;
  cgltf_options options{};
  options.file.read = &MapFileRead;
  options.file.release = &MapFileRelease;
  options.file.user_data = &mappings;
  cgltf_data *data = nullptr;
  if (cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success || data == nullptr) {
    vkr::log::Error("cgltf_parse_file failed for '{}'", path);
    return nullptr;
  }
  if (cgltf_load_buffers(&options, data, path.c_str()) != cgltf_result_success) {
    vkr::log::Error("cgltf_load_buffers failed for '{}'", path);
    cgltf_free(data);
    return nullptr;
  }

  auto scene = std::make_unique<ModelData>();
  scene->source_path = path;
  SceneBuilder builder{*scene, *data};

  // Images: keep a view into the mapped file instead of copying the encoded
  // bytes out of cgltf. Fall back to an owned copy only when the source data
  // was allocated by cgltf itself (e.g. base64 buffer).
  const std::string directory = DirectoryOf(path);
  scene->images.reserve(data->images_count);
  for (cgltf_size i = 0; i < data->images_count; ++i) {
    const cgltf_image &image = data->images[i];
    Image out;
    out.name = image.name != nullptr ? image.name : (image.uri != nullptr ? image.uri : "");
    if (image.buffer_view != nullptr) {
      const cgltf_buffer_view &view = *image.buffer_view;
      const auto *begin = static_cast<const std::byte *>(view.buffer->data) + view.offset;
      const auto size = static_cast<std::size_t>(view.size);
      if (auto mapping = mappings.FindContaining(begin, size)) {
        out.encoded = std::span<const std::byte>(begin, size);
        out.mapping = std::move(mapping);
      } else if (size > 0) {
        auto owned = std::make_shared<std::vector<std::byte>>(begin, begin + size);
        out.encoded = std::span<const std::byte>(*owned);
        out.owned_bytes = std::move(owned);
      }
    } else if (image.uri != nullptr && image.uri[0] != '\0') {
      if (std::strncmp(image.uri, "data:", 5) == 0) {
        vkr::log::Error("data-URI textures are not supported (image '{}')", out.name);
      } else if (auto mapping = mappings.Open(directory + image.uri)) {
        out.encoded = mapping->Bytes();
        out.mapping = std::move(mapping);
        if (out.encoded.empty()) {
          vkr::log::Error("failed to read glTF image '{}' relative to '{}'", image.uri, path);
        }
      } else {
        vkr::log::Error("failed to read glTF image '{}' relative to '{}'", image.uri, path);
      }
    }
    scene->images.push_back(std::move(out));
  }

  scene->textures.reserve(data->textures_count);
  for (cgltf_size i = 0; i < data->textures_count; ++i) {
    const cgltf_texture &texture = data->textures[i];
    Texture out;
    const cgltf_image *image = texture.has_basisu ? texture.basisu_image : texture.image;
    if (image != nullptr) {
      out.image = static_cast<std::int32_t>(image - data->images);
    }
    if (texture.sampler != nullptr) {
      out.sampler.mag_filter = MapMagFilter(texture.sampler->mag_filter);
      out.sampler.min_filter = MapMinFilter(texture.sampler->min_filter);
      out.sampler.mipmap_mode = MapMinMipmapMode(texture.sampler->min_filter);
      out.sampler.wrap_s = MapWrap(texture.sampler->wrap_s);
      out.sampler.wrap_t = MapWrap(texture.sampler->wrap_t);
    }
    scene->textures.push_back(out);
  }

  scene->materials.reserve(data->materials_count + 1);
  for (cgltf_size i = 0; i < data->materials_count; ++i) {
    scene->materials.push_back(ConvertMaterial(data->materials[i], builder));
  }

  const Mat4 identity = MatIdentity();
  builder.visited.assign(data->nodes_count, 0);
  if (data->scene != nullptr) {
    for (cgltf_size i = 0; i < data->scene->nodes_count; ++i) {
      builder.WalkNode(*data->scene->nodes[i], -1, identity);
    }
  } else {
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
      if (!builder.visited[i]) {
        builder.WalkNode(data->nodes[i], -1, identity);
      }
    }
  }

  // Animations: resolve channels to scene nodes (via the parallel source
  // list) and copy keyframe times/values out before cgltf_free().
  for (cgltf_size a = 0; a < data->animations_count; ++a) {
    const cgltf_animation &source = data->animations[a];
    Animation animation;
    animation.name = source.name != nullptr ? source.name : "";
    for (cgltf_size c = 0; c < source.channels_count; ++c) {
      const cgltf_animation_channel &channel = source.channels[c];
      if (channel.sampler == nullptr || channel.sampler->input == nullptr
          || channel.sampler->output == nullptr || channel.target_node == nullptr) {
        continue;
      }
      AnimationChannel converted;
      std::int32_t node_index = -1;
      for (std::size_t n = 0; n < builder.node_sources.size(); ++n) {
        if (builder.node_sources[n] == channel.target_node) {
          node_index = static_cast<std::int32_t>(n);
          break;
        }
      }
      if (node_index < 0) {
        continue;
      }
      switch (channel.target_path) {
        case cgltf_animation_path_type_translation:
          converted.path = AnimationChannel::Path::kTranslation;
          break;
        case cgltf_animation_path_type_rotation:
          converted.path = AnimationChannel::Path::kRotation;
          break;
        case cgltf_animation_path_type_scale:
          converted.path = AnimationChannel::Path::kScale;
          break;
        default:
          continue;  // weights (morph targets) are not supported
      }
      converted.node = node_index;
      switch (channel.sampler->interpolation) {
        case cgltf_interpolation_type_step:
          converted.interpolation = Interpolation::kStep;
          break;
        case cgltf_interpolation_type_cubic_spline:
          converted.interpolation = Interpolation::kCubicSpline;
          break;
        case cgltf_interpolation_type_linear:
        default:
          converted.interpolation = Interpolation::kLinear;
          break;
      }
      const cgltf_accessor *input = channel.sampler->input;
      const cgltf_accessor *output = channel.sampler->output;
      converted.times.reserve(input->count);
      for (cgltf_size i = 0; i < input->count; ++i) {
        cgltf_float time = 0.0F;
        if (cgltf_accessor_read_float(input, i, &time, 1) != 0) {
          converted.times.push_back(time);
        }
      }
      const cgltf_size components = cgltf_num_components(output->type);
      converted.values.reserve(output->count);
      for (cgltf_size i = 0; i < output->count; ++i) {
        cgltf_float raw[4] = {};
        std::array<float, 4> value = {0.0F, 0.0F, 0.0F, 0.0F};
        if (cgltf_accessor_read_float(output, i, raw, components) != 0) {
          for (cgltf_size component = 0; component < components && component < 4; ++component) {
            value[component] = raw[component];
          }
        }
        converted.values.push_back(value);
      }
      if (!converted.times.empty()) {
        animation.duration = std::max(animation.duration, converted.times.back());
      }
      animation.channels.push_back(std::move(converted));
    }
    if (!animation.channels.empty()) {
      scene->animations.push_back(std::move(animation));
    }
  }

  // Append the default material referenced by material-less primitives.
  Material fallback;
  fallback.name = "<default>";
  scene->materials.push_back(fallback);
  const std::uint32_t fallback_index = static_cast<std::uint32_t>(scene->materials.size() - 1);
  for (Mesh &mesh : scene->meshes) {
    for (MeshPrimitive &primitive : mesh.primitives) {
      if (primitive.material == UINT32_MAX) {
        primitive.material = fallback_index;
      }
    }
  }
  if (!builder.fit_started && scene->has_bounds) {
    std::memcpy(scene->fit_min, scene->bounds_min, sizeof(scene->fit_min));
    std::memcpy(scene->fit_max, scene->bounds_max, sizeof(scene->fit_max));
  }

  cgltf_free(data);
  return scene;
}

}  // namespace vkr
