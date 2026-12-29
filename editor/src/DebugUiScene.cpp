#include <algorithm>
#include <cstddef>
#include <string>

#include "core/MathUtil.hpp"
#include "editor/DebugUi.hpp"

#include <imgui.h>

namespace vkr {

void DebugUi::BuildSceneWindow(const UiContext &context) {
  ImGui::SetNextWindowPos(ImVec2(10.0F, 10.0F), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(300.0F, 420.0F), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Scene", nullptr)) {
    ImGui::End();
    return;
  }
  if (context.world == nullptr || context.assets == nullptr) {
    ImGui::TextUnformatted("No world.");
    ImGui::End();
    return;
  }
  entt::registry &registry = context.world->Registry();
  if (ImGui::Button("Add instance")) {
    entt::entity source_root = entt::null;
    for (const entt::entity entity : registry.view<PrefabRoot>()) {
      source_root = entity;
      break;
    }
    if (source_root != entt::null) {
      const AssetId asset = registry.get<PrefabRoot>(source_root).asset;
      const ModelData *model = context.assets->Model(asset);
      float spacing = 1.0F;
      if (model != nullptr) {
        spacing = std::max(model->fit_max[0] - model->fit_min[0], 1.0F);
      }
      std::size_t count = 0;
      for (const entt::entity entity : registry.view<PrefabRoot>()) {
        if (registry.get<PrefabRoot>(entity).asset == asset) {
          ++count;
        }
      }
      LocalTransform root;
      root.translation.x = spacing * 1.15F * static_cast<float>(count);
      context.world->InstantiatePrefab(*context.assets, asset, root);
    }
  }
  ImGui::SameLine();
  const std::size_t entity_count = registry.view<LocalTransform>().size();
  ImGui::Text("%zu entities", entity_count);
  glm::vec3 light_target(0.0F);
  if (context.camera != nullptr) {
    light_target = glm::vec3(context.camera->target[0], context.camera->target[1],
                             context.camera->target[2]);
  }
  if (ImGui::Button("Add point light")) {
    const entt::entity light = context.world->CreateEntity("Point light");
    context.world->Registry().emplace<PointLight>(light);
    context.world->Registry().get<LocalTransform>(light).translation =
        light_target + glm::vec3(0.8F, 0.9F, 0.6F);
    context.world->MarkTransformDirty(light);
  }
  ImGui::SameLine();
  if (ImGui::Button("Add spot light")) {
    const entt::entity light = context.world->CreateEntity("Spot light");
    context.world->Registry().emplace<SpotLight>(light);
    LocalTransform local;
    local.translation = light_target + glm::vec3(1.2F, 2.0F, 1.2F);
    local.rotation = QuatLookAlong(light_target - local.translation);
    context.world->Registry().get<LocalTransform>(light) = local;
    context.world->MarkTransformDirty(light);
  }
  if (!registry.valid(selected_entity_)) {
    selected_entity_ = entt::null;
  }
  for (const entt::entity entity : registry.view<LocalTransform>()) {
    if (const Parent *parent = registry.try_get<Parent>(entity);
        parent == nullptr || !registry.valid(parent->value)) {
      DrawEntityTree(context, entity);
    }
  }
  ImGui::Separator();
  ImGui::TextUnformatted("Loaded assets");
  const auto asset_ids = context.assets->ModelIds();
  for (const AssetId asset : asset_ids) {
    const std::string *path = context.assets->ModelPath(asset);
    std::string name = path != nullptr ? *path : "<asset>";
    const std::size_t slash = name.find_last_of("/\\");
    if (slash != std::string::npos) {
      name = name.substr(slash + 1);
    }
    ImGui::PushID(static_cast<int>(asset.value & 0x7fffffff));
    ImGui::TextUnformatted(name.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("unload") && context.on_unload_asset) {
      context.on_unload_asset(asset);
      if (!registry.valid(selected_entity_)) {
        ClearSelection();
      }
      ImGui::PopID();
      break;
    }
    ImGui::PopID();
  }
  ImGui::End();
}

void DebugUi::DrawEntityTree(const UiContext &context, entt::entity entity) {
  entt::registry &registry = context.world->Registry();
  if (!registry.valid(entity)) {
    return;
  }
  std::string label = "Entity #" + std::to_string(static_cast<std::uint32_t>(entity));
  if (const Name *name = registry.try_get<Name>(entity);
      name != nullptr && !name->value.empty()) {
    label = name->value;
  }
  if (registry.all_of<CameraComponent>(entity)) {
    label += " [camera]";
  }
  if (registry.all_of<DirectionalLight>(entity)) {
    label += " [light]";
  }
  if (registry.all_of<PointLight>(entity)) {
    label += " [point light]";
  }
  if (registry.all_of<SpotLight>(entity)) {
    label += " [spot light]";
  }
  if (registry.all_of<PrefabRoot>(entity)) {
    label += " [prefab]";
  }
  const bool selected = selected_entity_ == entity;
  bool open = false;
  const Children *children = registry.try_get<Children>(entity);
  if (children != nullptr && !children->value.empty()) {
    const ImGuiTreeNodeFlags flags = selected ? ImGuiTreeNodeFlags_Selected : 0;
    ImGui::SetNextItemOpen(true, ImGuiCond_Once);
    open = ImGui::TreeNodeEx(label.c_str(), flags);
    if (ImGui::IsItemClicked(0)) {
      SelectEntity(context, entity);
    }
  } else if (ImGui::Selectable(label.c_str(), selected)) {
    SelectEntity(context, entity);
  }
  ImGui::SameLine();
  ImGui::PushID(static_cast<int>(entity));
  bool visible = context.world->EffectiveVisible(entity);
  if (ImGui::Checkbox("##visible", &visible)) {
    context.world->SetVisible(entity, visible);
  }
  ImGui::PopID();
  if (open) {
    if (const Children *current_children = registry.try_get<Children>(entity);
        current_children != nullptr) {
      const std::vector<entt::entity> copy = current_children->value;
      for (const entt::entity child : copy) {
        DrawEntityTree(context, child);
      }
    }
    ImGui::TreePop();
  }
}

}  // namespace vkr
