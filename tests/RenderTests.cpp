#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "render/DrawList.hpp"
#include "render/LightClusters.hpp"
#include "render/Material.hpp"
#include "render/RenderTypes.hpp"
#include "render/RenderWorld.hpp"
#include "render/ShadowCascades.hpp"
#include "render/Taa.hpp"

#include <doctest/doctest.h>

namespace vkr::test {
namespace {

auto MakeMeshDesc(std::vector<Vertex> &vertices, std::vector<std::uint32_t> &indices,
                  std::vector<MeshPrimitiveDesc> &primitives) -> MeshDesc {
  vertices.assign(6, Vertex{});
  indices = {0, 1, 2, 3, 4, 5};
  primitives.clear();
  MeshPrimitiveDesc first;
  first.first_index = 0;
  first.index_count = 3;
  first.bounds_min[0] = -1.0F;
  first.bounds_min[1] = -1.0F;
  first.bounds_min[2] = -1.0F;
  first.bounds_max[0] = 1.0F;
  first.bounds_max[1] = 1.0F;
  first.bounds_max[2] = 1.0F;
  first.has_bounds = true;
  primitives.push_back(first);
  return MeshDesc{
      .vertices = std::span<const Vertex>(vertices),
      .indices = std::span<const std::uint32_t>(indices),
      .primitives = std::span<const MeshPrimitiveDesc>(primitives),
  };
}

}  // namespace

TEST_CASE("LightClusterGridFitsViewportAndCapacity") {
  const LightClusterGrid hd = ChooseLightClusterGrid(1280, 720);
  CHECK(hd.tile_size == 32U);
  CHECK(hd.tiles_x == 40U);
  CHECK(hd.tiles_y == 23U);
  CHECK(hd.slices == kClusterDepthSlices);
  CHECK(hd.cluster_count == hd.tiles_x * hd.tiles_y * hd.slices);
  CHECK(hd.cluster_count <= kClusterMaxCount);

  const LightClusterGrid uhd = ChooseLightClusterGrid(3840, 2160);
  CHECK(uhd.cluster_count <= kClusterMaxCount);
  CHECK(uhd.tile_size > hd.tile_size);
  CHECK(uhd.tiles_x * uhd.tile_size >= 3840U);
  CHECK(uhd.tiles_y * uhd.tile_size >= 2160U);

  const LightClusterGrid tiny = ChooseLightClusterGrid(1, 1);
  CHECK(tiny.tiles_x == 1U);
  CHECK(tiny.tiles_y == 1U);
  CHECK(tiny.cluster_count == kClusterDepthSlices);
  CHECK(kLightClusterBufferBytes
        == static_cast<std::size_t>(kClusterMaxCount) * (kClusterMaxLights + 1U)
               * sizeof(std::uint32_t));
}

TEST_CASE("TaaJitterProjectionShiftsNdcBySubpixelOffset") {
  const float width = 1280.0F;
  const float height = 720.0F;
  const glm::mat4 projection = MatPerspective(glm::radians(60.0F), width / height, 0.1F, 100.0F);
  const glm::vec3 view_point(0.4F, -0.2F, -3.0F);
  const glm::vec4 base_clip = projection * glm::vec4(view_point, 1.0F);
  const glm::vec2 base_ndc = glm::vec2(base_clip) / base_clip.w;

  const glm::vec2 jitter(0.25F, -0.5F);
  const glm::mat4 jittered = ApplyProjectionJitter(projection, jitter, width, height);
  const glm::vec4 clip = jittered * glm::vec4(view_point, 1.0F);
  const glm::vec2 ndc = glm::vec2(clip) / clip.w;
  CHECK((ndc.x - base_ndc.x) == doctest::Approx(2.0F * jitter.x / width).epsilon(1e-5F));
  CHECK((ndc.y - base_ndc.y) == doctest::Approx(2.0F * jitter.y / height).epsilon(1e-5F));

  // The jitter cycle spans both axes and stays within one pixel.
  float min_x = 1.0F;
  float max_x = -1.0F;
  float min_y = 1.0F;
  float max_y = -1.0F;
  for (std::uint32_t i = 0; i < kTaaSampleCount; ++i) {
    const glm::vec2 offset = TaaJitterPixels(i);
    CHECK(std::abs(offset.x) <= 0.5F);
    CHECK(std::abs(offset.y) <= 0.5F);
    min_x = std::min(min_x, offset.x);
    max_x = std::max(max_x, offset.x);
    min_y = std::min(min_y, offset.y);
    max_y = std::max(max_y, offset.y);
  }
  CHECK(max_x - min_x > 0.8F);
  CHECK(max_y - min_y > 0.8F);
}

TEST_CASE("ShadowCascadesFitAndCoverSlices") {
  const glm::vec3 eye(0.0F, 2.0F, 8.0F);
  const glm::mat4 view = glm::lookAtRH(eye, glm::vec3(0.0F), glm::vec3(0.0F, 1.0F, 0.0F));
  const glm::mat4 proj = MatPerspective(glm::radians(60.0F), 16.0F / 9.0F, 0.1F, 100.0F);
  const glm::vec3 light_dir = glm::normalize(glm::vec3(0.3F, 1.0F, 0.4F));
  const ShadowCascades cascades =
      FitShadowCascades(view, proj, eye, light_dir, 0.1F, 100.0F, true,
                        glm::vec3(-2.0F, -1.0F, -2.0F), glm::vec3(2.0F, 1.5F, 2.0F));

  CHECK(cascades.far_distance > 0.1F);
  CHECK(cascades.far_distance <= 100.0F);
  CHECK((cascades.splits[2]) == doctest::Approx(cascades.far_distance).epsilon(1e-5F));
  CHECK(cascades.splits[0] > 0.1F);
  CHECK(cascades.splits[0] < cascades.splits[1]);
  CHECK(cascades.splits[1] < cascades.splits[2]);

  const glm::mat4 inv_view_proj = glm::inverse(proj * view);
  const std::array<glm::vec2, 4> ndc = {glm::vec2(-1.0F, -1.0F), glm::vec2(1.0F, -1.0F),
                                        glm::vec2(1.0F, 1.0F), glm::vec2(-1.0F, 1.0F)};
  for (std::size_t cascade = 0; cascade < 3; ++cascade) {
    CHECK(cascades.texel_world[cascade] > 0.0F);
    for (int column = 0; column < 4; ++column) {
      for (int row = 0; row < 4; ++row) {
        CHECK(std::isfinite(cascades.light_view_proj[cascade][column][row]));
      }
    }
    for (const glm::vec4 &plane : cascades.frusta[cascade].planes) {
      CHECK((glm::length(glm::vec3(plane))) == doctest::Approx(1.0F).epsilon(1e-4F));
    }
    const float split_near = cascade == 0 ? 0.1F : cascades.splits[cascade - 1];
    const float split_far = cascades.splits[cascade];
    for (const glm::vec2 &corner_ndc : ndc) {
      const glm::vec4 far_h = inv_view_proj * glm::vec4(corner_ndc.x, corner_ndc.y, 1.0F, 1.0F);
      const glm::vec3 far_world = glm::vec3(far_h / far_h.w);
      const glm::vec4 far_view = view * glm::vec4(far_world, 1.0F);
      const float ray_depth = std::max(-far_view.z, 1e-4F);
      const glm::vec3 ray = (far_world - eye) / ray_depth;
      for (const float distance : {split_near, split_far}) {
        const glm::vec3 world = eye + ray * distance;
        const glm::vec4 clip = cascades.light_view_proj[cascade] * glm::vec4(world, 1.0F);
        CHECK_GE(clip.x, -1.01F);
        CHECK_LE(clip.x, 1.01F);
        CHECK_GE(clip.y, -1.01F);
        CHECK_LE(clip.y, 1.01F);
        CHECK_GE(clip.z, -0.01F);
        CHECK_LE(clip.z, 1.01F);
      }
    }
  }

  const ShadowCascades unbounded = FitShadowCascades(view, proj, eye, light_dir, 0.1F, 100.0F,
                                                     false, glm::vec3(0.0F), glm::vec3(0.0F));
  CHECK((unbounded.far_distance) == doctest::Approx(100.0F).epsilon(1e-4F));
  CHECK(unbounded.splits[0] < unbounded.splits[1]);
  CHECK(unbounded.splits[1] < unbounded.splits[2]);
}

TEST_CASE("DrawListBuildsClassifiesAndUpdatesItems") {
  RenderWorld world;
  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<MeshPrimitiveDesc> primitives;
  const MeshDesc desc = MakeMeshDesc(vertices, indices, primitives);
  MeshPrimitiveDesc second = primitives[0];
  second.first_index = 3;
  second.excluded_from_fit = true;
  primitives.push_back(second);

  const MeshHandle mesh = world.CreateMesh(MeshDesc{
      .vertices = desc.vertices,
      .indices = desc.indices,
      .primitives = std::span<const MeshPrimitiveDesc>(primitives),
  });
  REQUIRE(mesh);

  const InstanceHandle visible = world.AddInstance(InstanceDesc{.mesh = mesh});
  InstanceDesc mirrored_desc;
  mirrored_desc.mesh = mesh;
  mirrored_desc.transform = glm::scale(glm::mat4(1.0F), glm::vec3(-1.0F, 1.0F, 1.0F));
  const InstanceHandle mirrored = world.AddInstance(mirrored_desc);
  REQUIRE(visible);
  REQUIRE(mirrored);
  REQUIRE(world.ObjectHighWater() == 4U);

  const glm::mat4 view =
      glm::lookAtRH(glm::vec3(0.0F, 0.0F, 5.0F), glm::vec3(0.0F), glm::vec3(0.0F, 1.0F, 0.0F));
  RenderSettings settings;
  DrawList draw_list;
  draw_list.Build(world, view, settings, true);
  REQUIRE(draw_list.ItemCount() == 4U);
  // Dynamic buckets: one back-face bucket for the visible instance and one
  // mirrored bucket for the mirrored instance (each with two primitives).
  REQUIRE(draw_list.Buckets().size() == 3U);
  CHECK(draw_list.Header().camera_bucket_count == 2U);
  CHECK(draw_list.Header().shadow_arg_base == 4U);
  CHECK(draw_list.Buckets()[0].pass == BucketPass::kGBuffer);
  CHECK(draw_list.Buckets()[0].capacity == 2U);
  CHECK(draw_list.Buckets()[1].key.mirrored);
  CHECK(draw_list.Buckets()[1].capacity == 2U);
  CHECK(draw_list.Buckets()[1].arg_offset == 2U);
  CHECK(draw_list.TotalCommandCapacity() == 10U);  // 4 camera + 3 cascades * 2 shadow
  CHECK(draw_list.Items()[0].first_index == 0U);
  CHECK(draw_list.Items()[0].vertex_offset == 0);
  CHECK(draw_list.Items()[0].index_count == 3U);
  CHECK(!draw_list.Items()[0].excluded_from_fit);
  CHECK(draw_list.Items()[1].first_index == 3U);
  CHECK(draw_list.Items()[1].vertex_offset == 0);
  CHECK(draw_list.Items()[1].excluded_from_fit);
  CHECK(draw_list.Items()[0].active);
  CHECK(draw_list.Items()[0].instance_handle == visible);
  CHECK(draw_list.Items()[2].instance_handle == mirrored);
  CHECK(draw_list.Items()[2].bucket_ids[kBucketIndexGBuffer]
        == draw_list.Items()[3].bucket_ids[kBucketIndexGBuffer]);
  CHECK(draw_list.Items()[0].bucket_ids[kBucketIndexGBuffer]
        != draw_list.Items()[2].bucket_ids[kBucketIndexGBuffer]);
  // unlit materials share the default shadow bucket (single entry after the
  // two camera buckets).
  CHECK(draw_list.Buckets()[2].pass == BucketPass::kShadow);
  CHECK(draw_list.Buckets()[2].capacity == 2U);
  CHECK(draw_list.Header().shadow_arg_base == 4U);

  // Wireframe replaces the pipeline during recording; buckets are unchanged.
  const std::size_t bucket_count = draw_list.Buckets().size();
  const std::uint32_t commands = draw_list.TotalCommandCapacity();
  settings.debug.wireframe = true;
  draw_list.Build(world, view, settings, true);
  CHECK(draw_list.Buckets().size() == bucket_count);
  CHECK(draw_list.TotalCommandCapacity() == commands);

  // Hidden instances stay in the list (object IDs remain stable) but are inactive.
  world.SetVisible(visible, false);
  draw_list.Build(world, view, settings, true);
  CHECK(draw_list.ItemCount() == 4U);
  CHECK(!draw_list.Items()[0].active);
  CHECK(!draw_list.Items()[1].active);
  CHECK(draw_list.Items()[2].active);
  CHECK(draw_list.Items()[0].bucket_ids[kBucketIndexGBuffer] == kNoBucket);
  CHECK(draw_list.Items()[2].bucket_ids[kBucketIndexGBuffer] != kNoBucket);
  CHECK(draw_list.Buckets().size() == 2U);
}

TEST_CASE("MaterialRegistryValidatesDescriptors") {
  const std::array<std::uint32_t, 1> dummy{0};
  const ShaderVariant variant{
      .vert = std::span<const std::uint32_t>(dummy),
      .frag = std::span<const std::uint32_t>(dummy),
  };
  MaterialRegistry registry;
  const MaterialTypeId pbr = RegisterBuiltinMaterialTypes(registry);
  REQUIRE(pbr != kInvalidMaterialTypeId);
  CHECK(registry.Find(kPbrMaterialTypeId) == pbr);
  REQUIRE(registry.Get(pbr) != nullptr);
  CHECK(registry.Get(pbr)->param_size == 176U);
  CHECK(registry.Get(pbr)->path == ShadingPath::kDeferred);

  // Duplicate ids are rejected.
  MaterialTypeDesc duplicate;
  duplicate.id = "pbr";
  duplicate.variants[static_cast<std::size_t>(PassKind::kGBuffer)] = variant;
  CHECK(registry.Register(duplicate) == kInvalidMaterialTypeId);

  // Parameter blocks larger than the fixed 256-byte slot are rejected.
  MaterialTypeDesc oversized;
  oversized.id = "oversized";
  oversized.param_size = 257;
  oversized.variants[static_cast<std::size_t>(PassKind::kGBuffer)] = variant;
  CHECK(registry.Register(oversized) == kInvalidMaterialTypeId);

  // Blend materials must use the forward path.
  MaterialTypeDesc bad_blend;
  bad_blend.id = "blend_deferred";
  bad_blend.blend = BlendMode::kBlend;
  bad_blend.variants[static_cast<std::size_t>(PassKind::kGBuffer)] = variant;
  CHECK(registry.Register(bad_blend) == kInvalidMaterialTypeId);

  // Masked materials require a shadow variant.
  MaterialTypeDesc masked;
  masked.id = "masked_no_shadow";
  masked.blend = BlendMode::kMasked;
  masked.variants[static_cast<std::size_t>(PassKind::kGBuffer)] = variant;
  CHECK(registry.Register(masked) == kInvalidMaterialTypeId);

  // A valid forward blend material registers with metadata.
  static const std::array<MaterialParamDesc, 1> params = {
      MaterialParamDesc{.name = "amount",
                        .offset = 0,
                        .type = MaterialParamType::kFloat,
                        .min_value = 0.0F,
                        .max_value = 1.0F,
                        .step = 0.01F},
  };
  MaterialTypeDesc forward;
  forward.id = "water";
  forward.path = ShadingPath::kForward;
  forward.blend = BlendMode::kBlend;
  forward.param_size = 16;
  forward.variants[static_cast<std::size_t>(PassKind::kForward)] = variant;
  forward.params = std::span<const MaterialParamDesc>(params);
  const MaterialTypeId water = registry.Register(forward);
  REQUIRE(water != kInvalidMaterialTypeId);
  REQUIRE(registry.Get(water) != nullptr);
  CHECK(registry.Get(water)->id_string == "water");
  CHECK(registry.Get(water)->path == ShadingPath::kForward);
  CHECK(registry.Get(water)->blend == BlendMode::kBlend);
  CHECK(registry.Get(water)->params.size() == 1U);
  CHECK(registry.Find("water") == water);
  CHECK(registry.Count() == 2U);
}

TEST_CASE("MeshArenaAllocatesDistinctOffsetsWithoutRebasing") {
  RenderWorld world;
  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<MeshPrimitiveDesc> primitives;
  const MeshDesc desc = MakeMeshDesc(vertices, indices, primitives);
  const MeshHandle first = world.CreateMesh(desc);
  const MeshHandle second = world.CreateMesh(desc);
  REQUIRE(first);
  REQUIRE(second);
  const RenderWorld::MeshSlot *first_slot = world.Meshes().Get(first);
  const RenderWorld::MeshSlot *second_slot = world.Meshes().Get(second);
  REQUIRE(first_slot != nullptr);
  REQUIRE(second_slot != nullptr);
  CHECK(first_slot->vertex_offset == 0U);
  CHECK(first_slot->index_offset == 0U);
  CHECK(first_slot->primitives[0].first_index == 0U);
  CHECK(second_slot->vertex_offset == vertices.size());
  CHECK(second_slot->index_offset == indices.size());
  CHECK(second_slot->primitives[0].first_index == 0U);

  const InstanceHandle instance = world.AddInstance(InstanceDesc{.mesh = second});
  REQUIRE(instance);
  const glm::mat4 view(1.0F);
  RenderSettings settings;
  DrawList draw_list;
  draw_list.Build(world, view, settings, false);
  REQUIRE(draw_list.ItemCount() == 1U);
  CHECK(draw_list.Items()[0].first_index == indices.size());
  CHECK(draw_list.Items()[0].vertex_offset == static_cast<std::int32_t>(vertices.size()));

  // Destroying a mesh returns its arena ranges for reuse without moving the
  // surviving mesh's offsets.
  world.DestroyMesh(first, 0);
  const MeshHandle third = world.CreateMesh(desc);
  REQUIRE(third);
  const RenderWorld::MeshSlot *third_slot = world.Meshes().Get(third);
  REQUIRE(third_slot != nullptr);
  CHECK(third_slot->vertex_offset == 0U);
  CHECK(third_slot->index_offset == 0U);
  const RenderWorld::MeshSlot *still_second = world.Meshes().Get(second);
  REQUIRE(still_second != nullptr);
  CHECK(still_second->vertex_offset == vertices.size());
  CHECK(still_second->index_offset == indices.size());
}

TEST_CASE("RenderWorldObjectSlotsReuseAfterTimeline") {
  RenderWorld world;
  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<MeshPrimitiveDesc> primitives;
  const MeshDesc desc = MakeMeshDesc(vertices, indices, primitives);
  const MeshHandle mesh = world.CreateMesh(desc);
  REQUIRE(mesh);

  const InstanceHandle first = world.AddInstance(InstanceDesc{.mesh = mesh});
  REQUIRE(first);
  REQUIRE(world.ObjectHighWater() == 1U);

  // Retiring at timeline 10 keeps slot 0 out of circulation until garbage
  // collection sees a completed timeline >= 10.
  world.Remove(first, 10);
  CHECK(!world.Instances().Contains(first));
  CHECK(world.Instances().Get(first) == nullptr);

  const InstanceHandle second = world.AddInstance(InstanceDesc{.mesh = mesh});
  REQUIRE(second);
  REQUIRE(world.ObjectHighWater() == 2U);

  const glm::mat4 view(1.0F);
  RenderSettings settings;
  DrawList draw_list;
  draw_list.Build(world, view, settings, false);
  REQUIRE(draw_list.ItemCount() == 2U);
  CHECK(!draw_list.Items()[0].active);
  CHECK(draw_list.Items()[1].active);
  CHECK(draw_list.Items()[1].instance_handle == second);

  world.CollectGarbage(9);
  const InstanceHandle third = world.AddInstance(InstanceDesc{.mesh = mesh});
  REQUIRE(third);
  CHECK(world.ObjectHighWater() == 3U);

  world.CollectGarbage(10);
  const InstanceHandle fourth = world.AddInstance(InstanceDesc{.mesh = mesh});
  REQUIRE(fourth);
  CHECK(world.ObjectHighWater() == 3U);
  draw_list.Build(world, view, settings, false);
  REQUIRE(draw_list.ItemCount() == 3U);
  CHECK(draw_list.Items()[0].active);
  CHECK(draw_list.Items()[0].instance_handle == fourth);
  CHECK(draw_list.Items()[1].active);
  CHECK(draw_list.Items()[2].active);
}

TEST_CASE("LocalLightsPackAndPrimaryStaysDirectional") {
  RenderWorld world;
  LightDesc point;
  point.type = LightType::kPoint;
  point.position = {1.0F, 2.0F, 3.0F};
  point.color = {1.0F, 0.5F, 0.25F};
  point.intensity = 20.0F;
  point.range = 8.0F;
  const LightHandle point_handle = world.AddLight(point);
  REQUIRE(point_handle);

  LightDesc spot;
  spot.type = LightType::kSpot;
  spot.position = {0.0F, 5.0F, 2.0F};
  spot.direction = {0.0F, -2.0F, 0.0F};  // normalized during packing
  spot.color = {0.2F, 0.4F, 0.6F};
  spot.intensity = 30.0F;
  spot.range = 12.0F;
  spot.inner_cone_deg = 30.0F;
  spot.outer_cone_deg = 60.0F;
  const LightHandle spot_handle = world.AddLight(spot);
  REQUIRE(spot_handle);

  // Non-directional lights must never become the CSM primary light.
  CHECK(world.PrimaryLight().type == LightType::kDirectional);
  CHECK((world.PrimaryLight().intensity) == doctest::Approx(5.0F).epsilon(1e-5F));

  LightDesc directional;
  directional.direction = {0.0F, 1.0F, 0.0F};
  directional.intensity = 2.5F;
  const LightHandle directional_handle = world.AddLight(directional);
  REQUIRE(directional_handle);
  CHECK(world.PrimaryLight().type == LightType::kDirectional);
  CHECK((world.PrimaryLight().intensity) == doctest::Approx(2.5F).epsilon(1e-5F));
  directional.intensity = 4.0F;
  world.UpdateLight(directional_handle, directional);
  CHECK((world.PrimaryLight().intensity) == doctest::Approx(4.0F).epsilon(1e-5F));

  GpuLightData packed{};
  CHECK(!PackLightData(directional, packed));

  REQUIRE(PackLightData(point, packed));
  CHECK((packed.position_range[0]) == doctest::Approx(1.0F).epsilon(1e-5F));
  CHECK((packed.position_range[1]) == doctest::Approx(2.0F).epsilon(1e-5F));
  CHECK((packed.position_range[2]) == doctest::Approx(3.0F).epsilon(1e-5F));
  CHECK((packed.position_range[3]) == doctest::Approx(8.0F).epsilon(1e-5F));
  CHECK((packed.color_inner[0]) == doctest::Approx(20.0F).epsilon(1e-4F));
  CHECK((packed.color_inner[1]) == doctest::Approx(10.0F).epsilon(1e-4F));
  CHECK((packed.color_inner[2]) == doctest::Approx(5.0F).epsilon(1e-4F));
  CHECK(packed.type_params[0] == 0U);

  REQUIRE(PackLightData(spot, packed));
  CHECK((packed.direction_outer[0]) == doctest::Approx(0.0F).epsilon(1e-5F));
  CHECK((packed.direction_outer[1]) == doctest::Approx(-1.0F).epsilon(1e-5F));
  CHECK((packed.direction_outer[2]) == doctest::Approx(0.0F).epsilon(1e-5F));
  CHECK((packed.direction_outer[3]) == doctest::Approx(0.5F).epsilon(1e-5F));    // cos(60 deg)
  CHECK((packed.color_inner[3]) == doctest::Approx(0.8660254F).epsilon(1e-4F));  // cos(30 deg)
  CHECK((packed.color_inner[2]) == doctest::Approx(18.0F).epsilon(1e-4F));
  CHECK(packed.type_params[0] == 1U);

  LightDesc disabled = point;
  disabled.intensity = 0.0F;
  CHECK(!PackLightData(disabled, packed));

  world.RemoveLight(directional_handle);
  CHECK(world.PrimaryLight().type == LightType::kDirectional);
  CHECK((world.PrimaryLight().intensity)
        == doctest::Approx(5.0F).epsilon(1e-5F));  // default directional
  world.RemoveLight(point_handle);
  world.RemoveLight(spot_handle);
}

}  // namespace vkr::test
