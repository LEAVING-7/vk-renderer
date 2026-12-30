#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vkr {

// Material types separate surface shading (the material shader hooks) from the
// lighting/pass path (deferred GBuffer vs forward) and the blend mode.
enum class ShadingPath : std::uint8_t {
  kDeferred = 0,
  kForward = 1,
};

enum class BlendMode : std::uint8_t {
  kOpaque = 0,
  kMasked = 1,
  kBlend = 2,  // only valid with ShadingPath::kForward
};

enum class PassKind : std::uint32_t {
  kGBuffer = 0,
  kShadow = 1,
  kForward = 2,
  kCount = 3,
};

inline constexpr std::uint32_t kPassKindCount = static_cast<std::uint32_t>(PassKind::kCount);

// Fixed 256-byte parameter slot (kMaterialSlotBytes) in the global material
// table. Every material type interprets the slot with its own layout; first
// version rejects types whose parameter block exceeds the slot.

enum class MaterialParamType : std::uint8_t {
  kFloat,
  kVec2,
  kVec3,
  kVec4,
  kColor,
  kInt,
  kUInt,
  kBool,
  kTexture,
};

// Editor/serialization metadata for one field inside a material type's
// parameter block. Offsets are byte offsets into the 256-byte slot.
struct MaterialParamDesc {
  std::string name;
  std::uint32_t offset = 0;
  MaterialParamType type = MaterialParamType::kFloat;
  float min_value = 0.0F;
  float max_value = 0.0F;
  float step = 0.0F;
};

struct ShaderVariant {
  std::span<const std::uint32_t> vert;
  std::span<const std::uint32_t> frag;

  [[nodiscard]]
  auto Valid() const -> bool {
    return !vert.empty() && !frag.empty();
  }
};

struct MaterialTypeDesc {
  std::string_view id;
  ShadingPath path = ShadingPath::kDeferred;
  BlendMode blend = BlendMode::kOpaque;
  std::uint32_t param_size = 0;
  std::array<ShaderVariant, kPassKindCount> variants{};
  std::span<const MaterialParamDesc> params{};
  bool double_sided = false;
  bool depth_write = true;
  bool vertex_deform = false;
  // Opaque types that need a dedicated shadow shader (instead of the shared
  // depth-only default) set this; masked and deforming types always need one.
  bool custom_shadow = false;
  // Conservative bound expansion in local/world units for vertex deformation.
  float bounds_expand = 0.0F;
};

using MaterialTypeId = std::uint32_t;
inline constexpr MaterialTypeId kInvalidMaterialTypeId = 0xFFFFFFFFu;
inline constexpr std::string_view kPbrMaterialTypeId = "pbr";

struct MaterialTypeInfo {
  MaterialTypeId id = kInvalidMaterialTypeId;
  std::string id_string;
  ShadingPath path = ShadingPath::kDeferred;
  BlendMode blend = BlendMode::kOpaque;
  std::uint32_t param_size = 0;
  std::array<ShaderVariant, kPassKindCount> variants{};
  std::vector<MaterialParamDesc> params;
  bool double_sided = false;
  bool depth_write = true;
  bool vertex_deform = false;
  bool custom_shadow = false;
  float bounds_expand = 0.0F;

  [[nodiscard]]
  auto NeedsShadowVariant() const -> bool {
    return blend == BlendMode::kMasked || vertex_deform || custom_shadow;
  }
};

// Owns the registered material type descriptors. Registration only stores
// CPU data (SPIR-V spans must outlive the registry); GPU pipelines are created
// lazily by the passes when a material type first appears in a frame.
class MaterialRegistry final {
 public:
  MaterialRegistry() = default;
  MaterialRegistry(const MaterialRegistry &) = delete;
  auto operator=(const MaterialRegistry &) -> MaterialRegistry & = delete;
  ~MaterialRegistry() = default;

  // Returns kInvalidMaterialTypeId and logs an error on invalid or duplicate
  // descriptors (size > 256, missing required pass variants, blend outside
  // forward path, etc.).
  auto Register(const MaterialTypeDesc &desc) -> MaterialTypeId;
  [[nodiscard]]
  auto Find(std::string_view id) const -> MaterialTypeId;
  [[nodiscard]]
  auto Get(MaterialTypeId id) const -> const MaterialTypeInfo *;

  [[nodiscard]]
  auto Count() const -> std::uint32_t {
    return static_cast<std::uint32_t>(types_.size());
  }

  void Clear() { types_.clear(); }

 private:
  std::vector<MaterialTypeInfo> types_;
};

// Registers the built-in PBR material type ("pbr") backed by the repository
// shaders. Called by RenderWorld::Init before any user types.
auto RegisterBuiltinMaterialTypes(MaterialRegistry &registry) -> MaterialTypeId;

}  // namespace vkr
