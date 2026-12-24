#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "ui/DebugUi.hpp"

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

auto WorldMatrixOf(const Scene &scene, std::int32_t node_index) -> glm::mat4 {
  const SceneNodes &nodes = scene.Nodes();
  std::vector<std::int32_t> chain;
  for (std::int32_t current = node_index; current >= 0;
       current = nodes.parent[static_cast<std::size_t>(current)]) {
    chain.push_back(current);
  }
  glm::mat4 world(1.0F);
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    world *= nodes.local[static_cast<std::size_t>(*it)].Matrix();
  }
  return world;
}

}  // namespace

void DebugUi::BuildInspectorWindow(const UiContext &context) {
  const float display_width = ImGui::GetIO().DisplaySize.x;
  ImGui::SetNextWindowPos(ImVec2(display_width - 10.0F, 10.0F), ImGuiCond_FirstUseEver,
                          ImVec2(1.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(230.0F, 0.0F), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Inspector", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    return;
  }
  if (context.scene == nullptr || selected_node_ < 0
      || static_cast<std::size_t>(selected_node_) >= context.scene->NodeCount()) {
    ImGui::TextUnformatted("Select a node in the Scene tree.");
    ImGui::End();
    return;
  }
  Scene &scene = *context.scene;
  SceneNodes &nodes = scene.Nodes();
  const auto node_index = static_cast<std::size_t>(selected_node_);
  ImGui::PushID(selected_node_);
  if (ImGui::InputText("Name", inspector_name_, sizeof(inspector_name_))) {
    nodes.names[node_index] = inspector_name_;
  }
  bool visible = scene.NodeVisible(selected_node_);
  if (ImGui::Checkbox("Visible", &visible)) {
    scene.SetNodeVisible(selected_node_, visible);
  }
  Transform &local = nodes.local[node_index];
  bool changed = false;
  changed |= ImGui::DragFloat3("Translation", &local.translation.x, 0.05F);
  const glm::vec3 euler_deg = glm::degrees(EulerXYZFromQuat(local.rotation));
  float euler[3] = {euler_deg.x, euler_deg.y, euler_deg.z};
  if (ImGui::DragFloat3("Rotation (deg)", euler, 0.5F)) {
    local.rotation =
        glm::normalize(QuatFromEulerXYZ(glm::radians(glm::vec3(euler[0], euler[1], euler[2]))));
    changed = true;
  }
  changed |= ImGui::DragFloat3("Scale", &local.scale.x, 0.01F);
  if (changed) {
    scene.MarkDirty(selected_node_);
  }
  const glm::vec3 world_position(WorldMatrixOf(scene, selected_node_)[3]);
  ImGui::Text("World: %.2f %.2f %.2f", world_position.x, world_position.y, world_position.z);
  if (ImGui::Button("Reset transform")) {
    scene.SetLocal(selected_node_, nodes.initial[node_index]);
  }
  ImGui::Separator();
  const std::int32_t mesh_index = nodes.mesh[node_index];
  if (mesh_index >= 0 && static_cast<std::size_t>(mesh_index) < scene.Model().meshes.size()) {
    const Mesh &mesh = scene.Model().meshes[static_cast<std::size_t>(mesh_index)];
    ImGui::Text("Mesh: %s (%zu primitives)", mesh.name.empty() ? "<unnamed>" : mesh.name.c_str(),
                mesh.primitives.size());
    for (std::size_t i = 0; i < mesh.primitives.size(); ++i) {
      const MeshPrimitive &primitive = mesh.primitives[i];
      const char *material_name = "<none>";
      if (primitive.material < scene.Model().materials.size()) {
        const std::string &name = scene.Model().materials[primitive.material].name;
        material_name = name.empty() ? "<unnamed>" : name.c_str();
      }
      ImGui::Text("  [%zu] %s - %u tris", i, material_name, primitive.index_count / 3);
    }
  } else {
    ImGui::TextUnformatted("No mesh attached.");
  }
  if (scene.IsCameraNode(selected_node_) && selected_node_ == scene.CameraNode()) {
    ImGui::Text("Camera: fov %.1f deg, near %.3f, far %.1f", glm::degrees(scene.Camera().yfov),
                scene.Camera().znear, scene.Camera().zfar);
  }
  ImGui::PopID();
  ImGui::End();
}

}  // namespace vkr
