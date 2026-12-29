#include <algorithm>
#include <cmath>
#include <cstddef>

#include "editor/DebugUi.hpp"

#include <imgui.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vkr {
namespace {

auto QuatFromEulerXYZ(const glm::vec3 &radians) -> glm::quat {
  return glm::angleAxis(radians.z, glm::vec3(0.0F, 0.0F, 1.0F))
         * glm::angleAxis(radians.y, glm::vec3(0.0F, 1.0F, 0.0F))
         * glm::angleAxis(radians.x, glm::vec3(1.0F, 0.0F, 0.0F));
}

auto EulerXYZFromQuat(const glm::quat &q) -> glm::vec3 {
  const glm::mat3 m(q);
  const float pitch = std::asin(std::clamp(-m[0][2], -1.0F, 1.0F));
  const float roll = std::atan2(m[1][2], m[2][2]);
  const float yaw = std::atan2(m[0][1], m[0][0]);
  return glm::vec3(roll, pitch, yaw);
}

}  // namespace

void DebugUi::BuildInspectorWindow(const UiContext &context) {
  const float display_width = ImGui::GetIO().DisplaySize.x;
  ImGui::SetNextWindowPos(ImVec2(display_width - 10.0F, 10.0F), ImGuiCond_FirstUseEver,
                          ImVec2(1.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(250.0F, 0.0F), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Inspector", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    return;
  }
  if (context.world == nullptr || context.assets == nullptr
      || !context.world->Registry().valid(selected_entity_)) {
    ImGui::TextUnformatted("Select an entity in the Scene tree.");
    ImGui::End();
    return;
  }
  World &world = *context.world;
  entt::registry &registry = world.Registry();
  const entt::entity entity = selected_entity_;
  ImGui::PushID(static_cast<int>(entity));
  if (const StableId *id = registry.try_get<StableId>(entity); id != nullptr) {
    ImGui::Text("id: %llu", static_cast<unsigned long long>(id->value));
  }
  if (Name *name = registry.try_get<Name>(entity); name != nullptr) {
    if (ImGui::InputText("Name", inspector_name_, sizeof(inspector_name_))) {
      name->value = inspector_name_;
    }
  }
  bool visible = world.EffectiveVisible(entity);
  if (ImGui::Checkbox("Visible", &visible)) {
    world.SetVisible(entity, visible);
  }
  if (LocalTransform *local = registry.try_get<LocalTransform>(entity); local != nullptr) {
    bool changed = false;
    changed |= ImGui::DragFloat3("Translation", &local->translation.x, 0.05F);
    const glm::vec3 euler_deg = glm::degrees(EulerXYZFromQuat(local->rotation));
    float euler[3] = {euler_deg.x, euler_deg.y, euler_deg.z};
    if (ImGui::DragFloat3("Rotation (deg)", euler, 0.5F)) {
      local->rotation =
          glm::normalize(QuatFromEulerXYZ(glm::radians(glm::vec3(euler[0], euler[1], euler[2]))));
      changed = true;
    }
    changed |= ImGui::DragFloat3("Scale", &local->scale.x, 0.01F);
    if (changed) {
      world.MarkTransformDirty(entity);
    }
    if (ImGui::Button("Reset transform")) {
      if (const PrefabNode *node = registry.try_get<PrefabNode>(entity); node != nullptr) {
        *local = node->initial;
      } else {
        *local = LocalTransform{};
      }
      world.MarkTransformDirty(entity);
    }
    const glm::vec3 world_position(world.WorldMatrix(entity)[3]);
    ImGui::Text("World: %.2f %.2f %.2f", world_position.x, world_position.y, world_position.z);
  }
  if (const MeshRenderer *renderer = registry.try_get<MeshRenderer>(entity); renderer != nullptr) {
    ImGui::Separator();
    const ModelData *model = nullptr;
    std::uint32_t mesh_index = 0;
    if (context.assets->ResolveMesh(renderer->mesh, model, mesh_index)) {
      const Mesh &mesh = model->meshes[mesh_index];
      ImGui::Text("Mesh: %s (%zu primitives)",
                  mesh.name.empty() ? "<unnamed>" : mesh.name.c_str(), mesh.primitives.size());
      for (std::size_t i = 0; i < mesh.primitives.size(); ++i) {
        const MeshPrimitive &primitive = mesh.primitives[i];
        const char *material_name = "<none>";
        if (primitive.material < model->materials.size()) {
          const std::string &name = model->materials[primitive.material].name;
          material_name = name.empty() ? "<unnamed>" : name.c_str();
        }
        ImGui::Text("  [%zu] %s - %u tris", i, material_name, primitive.index_count / 3);
      }
    } else {
      ImGui::TextUnformatted("Mesh asset not loaded.");
    }
  } else {
    ImGui::Separator();
    ImGui::TextUnformatted("No mesh attached.");
  }
  if (const CameraComponent *camera = registry.try_get<CameraComponent>(entity); camera != nullptr) {
    ImGui::Text("Camera: fov %.1f deg, near %.3f, far %.1f", glm::degrees(camera->yfov),
                camera->znear, camera->zfar);
  }
  if (DirectionalLight *light = registry.try_get<DirectionalLight>(entity); light != nullptr) {
    ImGui::Separator();
    ImGui::TextUnformatted("Directional light");
    ImGui::SliderFloat("azimuth", &light->azimuth_deg, -180.0F, 360.0F, "%.0f deg");
    ImGui::SliderFloat("elevation", &light->elevation_deg, -5.0F, 90.0F, "%.0f deg");
    ImGui::SliderFloat("intensity", &light->intensity, 0.0F, 20.0F, "%.2f");
    ImGui::Checkbox("active", &light->active);
  }
  if (PointLight *light = registry.try_get<PointLight>(entity); light != nullptr) {
    ImGui::Separator();
    ImGui::TextUnformatted("Point light");
    ImGui::ColorEdit3("color", light->color);
    ImGui::DragFloat("intensity", &light->intensity, 0.5F, 0.0F, 10000.0F, "%.2f");
    ImGui::DragFloat("range", &light->range, 0.05F, 0.01F, 1000.0F, "%.2f");
    ImGui::Checkbox("active", &light->active);
  }
  if (SpotLight *light = registry.try_get<SpotLight>(entity); light != nullptr) {
    ImGui::Separator();
    ImGui::TextUnformatted("Spot light (emits along -Z)");
    ImGui::ColorEdit3("color", light->color);
    ImGui::DragFloat("intensity", &light->intensity, 0.5F, 0.0F, 10000.0F, "%.2f");
    ImGui::DragFloat("range", &light->range, 0.05F, 0.01F, 1000.0F, "%.2f");
    if (ImGui::DragFloat("inner angle", &light->inner_angle_deg, 0.25F, 0.0F, 179.0F,
                         "%.1f deg")) {
      light->inner_angle_deg = std::clamp(light->inner_angle_deg, 0.0F, light->outer_angle_deg);
    }
    if (ImGui::DragFloat("outer angle", &light->outer_angle_deg, 0.25F, 0.0F, 179.0F,
                         "%.1f deg")) {
      light->outer_angle_deg = std::clamp(light->outer_angle_deg, light->inner_angle_deg, 179.0F);
    }
    ImGui::Checkbox("active", &light->active);
  }
  ImGui::PopID();
  ImGui::End();
}

}  // namespace vkr
