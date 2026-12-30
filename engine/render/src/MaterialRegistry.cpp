#include "core/Log.hpp"
#include "gpu/MaterialTable.hpp"
#include "render/Material.hpp"

namespace vkr {

auto MaterialRegistry::Register(const MaterialTypeDesc &desc) -> MaterialTypeId {
  if (desc.id.empty()) {
    vkr::log::Error("material type registration requires a non-empty id");
    return kInvalidMaterialTypeId;
  }
  if (Find(desc.id) != kInvalidMaterialTypeId) {
    vkr::log::Error("material type '{}' is already registered", desc.id);
    return kInvalidMaterialTypeId;
  }
  if (desc.param_size > kMaterialSlotBytes) {
    vkr::log::Error("material type '{}' parameters exceed {} bytes", desc.id, kMaterialSlotBytes);
    return kInvalidMaterialTypeId;
  }
  if (desc.blend == BlendMode::kBlend && desc.path != ShadingPath::kForward) {
    vkr::log::Error("material type '{}': blend materials must use the forward path", desc.id);
    return kInvalidMaterialTypeId;
  }
  if (desc.path == ShadingPath::kDeferred
      && !desc.variants[static_cast<std::size_t>(PassKind::kGBuffer)].Valid()) {
    vkr::log::Error("material type '{}': deferred materials require a GBuffer variant", desc.id);
    return kInvalidMaterialTypeId;
  }
  if (desc.path == ShadingPath::kForward
      && !desc.variants[static_cast<std::size_t>(PassKind::kForward)].Valid()) {
    vkr::log::Error("material type '{}': forward materials require a forward variant", desc.id);
    return kInvalidMaterialTypeId;
  }
  const bool needs_shadow =
      desc.blend == BlendMode::kMasked || desc.vertex_deform || desc.custom_shadow;
  if (needs_shadow && !desc.variants[static_cast<std::size_t>(PassKind::kShadow)].Valid()) {
    vkr::log::Error(
        "material type '{}': masked/deforming/custom-shadow materials require a "
        "shadow variant",
        desc.id);
    return kInvalidMaterialTypeId;
  }
  for (const MaterialParamDesc &param : desc.params) {
    if (param.name.empty()) {
      vkr::log::Error("material type '{}': parameter metadata requires names", desc.id);
      return kInvalidMaterialTypeId;
    }
    if (param.offset >= desc.param_size) {
      vkr::log::Error("material type '{}': parameter '{}' offset {} exceeds param_size {}", desc.id,
                      param.name, param.offset, desc.param_size);
      return kInvalidMaterialTypeId;
    }
  }

  MaterialTypeInfo info;
  info.id = static_cast<MaterialTypeId>(types_.size());
  info.id_string = std::string(desc.id);
  info.path = desc.path;
  info.blend = desc.blend;
  info.param_size = desc.param_size;
  info.variants = desc.variants;
  info.params.assign(desc.params.begin(), desc.params.end());
  info.double_sided = desc.double_sided;
  info.depth_write = desc.depth_write;
  info.vertex_deform = desc.vertex_deform;
  info.custom_shadow = desc.custom_shadow;
  info.bounds_expand = desc.bounds_expand;
  types_.push_back(std::move(info));
  return types_.back().id;
}

auto MaterialRegistry::Find(std::string_view id) const -> MaterialTypeId {
  for (const MaterialTypeInfo &info : types_) {
    if (info.id_string == id) {
      return info.id;
    }
  }
  return kInvalidMaterialTypeId;
}

auto MaterialRegistry::Get(MaterialTypeId id) const -> const MaterialTypeInfo * {
  if (id >= types_.size()) {
    return nullptr;
  }
  return &types_[id];
}

}  // namespace vkr
