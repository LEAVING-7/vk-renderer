#include "world/SceneSchema.hpp"

#include <glaze/json.hpp>
#include <string>
#include <utility>

#include "world/SceneFormat.hpp"

namespace glz {

template <>
struct json_schema<vkr::scene::TransformData> {
  schema translation{.description = "Local translation in metres [x, y, z]",
                     .minItems = 3UL,
                     .maxItems = 3UL};
  schema rotation{.description = "Local rotation quaternion [x, y, z, w]",
                  .minItems = 4UL,
                  .maxItems = 4UL};
  schema scale{.description = "Local scale [x, y, z]", .minItems = 3UL, .maxItems = 3UL};
};

template <>
struct json_schema<vkr::scene::PrefabData> {
  schema path{
      .description = "glTF/GLB model path, relative to the working directory or absolute"};
  schema transform{.description = "Prefab root local transform"};
};

template <>
struct json_schema<vkr::scene::DirectionalLightData> {
  schema name{.description = "Entity name"};
  schema azimuth_deg{.description = "Sun azimuth in degrees"};
  schema elevation_deg{.description = "Sun elevation in degrees"};
  schema intensity{.description = "Directional light intensity", .minimum = 0.0};
  schema active{.description = "Whether the light is enabled"};
};

template <>
struct json_schema<vkr::scene::PointLightData> {
  schema name{.description = "Entity name"};
  schema transform{
      .description = "World position comes from the translation component of this transform"};
  schema color{.description = "Linear RGB color", .minItems = 3UL, .maxItems = 3UL};
  schema intensity{.description = "Light intensity (inverse-square falloff)", .minimum = 0.0};
  schema range{.description = "Cutoff distance in metres", .exclusiveMinimum = 0.0};
  schema active{.description = "Whether the light is enabled"};
};

template <>
struct json_schema<vkr::scene::SpotLightData> {
  schema name{.description = "Entity name"};
  schema transform{
      .description = "World position is the translation; the light emits along local -Z"};
  schema color{.description = "Linear RGB color", .minItems = 3UL, .maxItems = 3UL};
  schema intensity{.description = "Light intensity (inverse-square falloff)", .minimum = 0.0};
  schema range{.description = "Cutoff distance in metres", .exclusiveMinimum = 0.0};
  schema inner_angle_deg{
      .description = "Full-intensity inner cone half-angle in degrees (inner <= outer)",
      .minimum = 0.0,
      .maximum = 179.0};
  schema outer_angle_deg{
      .description = "Outer cone half-angle in degrees (light reaches zero here)",
      .minimum = 0.0,
      .maximum = 179.0};
  schema active{.description = "Whether the light is enabled"};
};

template <>
struct json_schema<vkr::scene::SceneData> {
  schema version{
      .description = "Scene format version (must be 3)", .minimum = 3.0, .maximum = 3.0};
  schema prefabs{.description = "Instanced model prefabs"};
  schema directional_lights{
      .description = "Directional lights; the first active one drives shadow cascades"};
  schema point_lights{.description = "Omnidirectional point lights"};
  schema spot_lights{.description = "Cone-shaped spot lights"};
};

}  // namespace glz

namespace vkr {
namespace {

struct SceneSchemaOpts : glz::opts {
  constexpr SceneSchemaOpts() {
    error_on_unknown_keys = true;
    error_on_missing_keys = true;
  }
};

struct SceneSchemaFormatOpts : glz::opts {
  constexpr SceneSchemaFormatOpts() {
    prettify = true;
    indentation_char = ' ';
    indentation_width = 2;
    new_lines_in_arrays = false;
  }
  char indentation_char = ' ';
  std::uint8_t indentation_width = 2;
  bool new_lines_in_arrays = false;
};

}  // namespace

auto WriteSceneSchema(std::string &out) -> bool {
  std::string minified;
  const auto ec = glz::write_json_schema<scene::SceneData, SceneSchemaOpts{}>(minified);
  if (ec || minified.size() < 2 || minified.front() != '{') {
    return false;
  }
  std::string with_schema =
      R"({"$schema":"https://json-schema.org/draft/2020-12/schema",)";
  with_schema.append(minified.begin() + 1, minified.end());
  std::string pretty = glz::prettify_json<SceneSchemaFormatOpts{}>(with_schema);
  if (pretty.empty()) {
    return false;
  }
  constexpr std::string_view kAutoTitle = "\"title\": \"vkr::scene::SceneData\"";
  if (const std::size_t title_pos = pretty.find(kAutoTitle); title_pos != std::string::npos) {
    pretty.replace(title_pos, kAutoTitle.size(), "\"title\": \"vkrscene\"");
  }
  pretty.push_back('\n');
  out = std::move(pretty);
  return true;
}

}  // namespace vkr
