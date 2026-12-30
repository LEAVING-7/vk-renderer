#include <array>
#include <cstddef>

#include "forward_frag_spv.h"
#include "gbuffer_frag_spv.h"
#include "gbuffer_vert_spv.h"
#include "render/Material.hpp"
#include "shadow_frag_spv.h"
#include "shadow_vert_spv.h"

namespace vkr {

auto RegisterBuiltinMaterialTypes(MaterialRegistry &registry) -> MaterialTypeId {
  // PBR parameter block mirror (slot bytes 0..175, see MaterialData).
  static const std::array<MaterialParamDesc, 12> params = {{
      {.name = "base_color",
       .offset = 0,
       .type = MaterialParamType::kColor,
       .min_value = 0.0F,
       .max_value = 1.0F,
       .step = 0.01F},
      {.name = "emissive",
       .offset = 16,
       .type = MaterialParamType::kVec3,
       .min_value = 0.0F,
       .max_value = 100.0F,
       .step = 0.01F},
      {.name = "metallic",
       .offset = 32,
       .type = MaterialParamType::kFloat,
       .min_value = 0.0F,
       .max_value = 1.0F,
       .step = 0.01F},
      {.name = "roughness",
       .offset = 36,
       .type = MaterialParamType::kFloat,
       .min_value = 0.0F,
       .max_value = 1.0F,
       .step = 0.01F},
      {.name = "alpha_cutoff",
       .offset = 40,
       .type = MaterialParamType::kFloat,
       .min_value = 0.0F,
       .max_value = 1.0F,
       .step = 0.01F},
      {.name = "normal_scale",
       .offset = 44,
       .type = MaterialParamType::kFloat,
       .min_value = 0.0F,
       .max_value = 4.0F,
       .step = 0.01F},
      {.name = "dielectric_f0",
       .offset = 48,
       .type = MaterialParamType::kVec3,
       .min_value = 0.0F,
       .max_value = 1.0F,
       .step = 0.01F},
      {.name = "clearcoat",
       .offset = 60,
       .type = MaterialParamType::kFloat,
       .min_value = 0.0F,
       .max_value = 1.0F,
       .step = 0.01F},
      {.name = "clearcoat_roughness",
       .offset = 64,
       .type = MaterialParamType::kFloat,
       .min_value = 0.0F,
       .max_value = 1.0F,
       .step = 0.01F},
      {.name = "occlusion_strength",
       .offset = 76,
       .type = MaterialParamType::kFloat,
       .min_value = 0.0F,
       .max_value = 1.0F,
       .step = 0.01F},
      {.name = "base_texture", .offset = 80, .type = MaterialParamType::kTexture},
      {.name = "base_sampler", .offset = 96, .type = MaterialParamType::kUInt},
  }};

  MaterialTypeDesc desc;
  desc.id = kPbrMaterialTypeId;
  desc.path = ShadingPath::kDeferred;
  desc.blend = BlendMode::kOpaque;
  desc.param_size = 176;
  desc.variants[static_cast<std::size_t>(PassKind::kGBuffer)] = ShaderVariant{
      .vert = std::span<const std::uint32_t>(gbuffer_vert_spv),
      .frag = std::span<const std::uint32_t>(gbuffer_frag_spv),
  };
  desc.variants[static_cast<std::size_t>(PassKind::kShadow)] = ShaderVariant{
      .vert = std::span<const std::uint32_t>(shadow_vert_spv),
      .frag = std::span<const std::uint32_t>(shadow_frag_spv),
  };
  desc.variants[static_cast<std::size_t>(PassKind::kForward)] = ShaderVariant{
      .vert = std::span<const std::uint32_t>(gbuffer_vert_spv),
      .frag = std::span<const std::uint32_t>(forward_frag_spv),
  };
  desc.params = std::span<const MaterialParamDesc>(params);
  desc.double_sided = false;
  desc.depth_write = true;
  return registry.Register(desc);
}

}  // namespace vkr
