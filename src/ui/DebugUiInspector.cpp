#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

#include "ui/DebugUi.hpp"

#include <imgui.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vkr {
namespace {

// XYZ Euler helpers (R = Rz * Ry * Rx) for the inspector's rotation fields.
// A matched pair: QuatFromEulerXYZ(EulerXYZFromQuat(q)) reproduces q up to
// the usual Euler singularity, which the inspector tolerates.
auto QuatFromEulerXYZ(const glm::vec3 &radians) -> glm::quat {
  return glm::angleAxis(radians.z, glm::vec3(0.0F, 0.0F, 1.0F))
         * glm::angleAxis(radians.y, glm::vec3(0.0F, 1.0F, 0.0F))
         * glm::angleAxis(radians.x, glm::vec3(1.0F, 0.0F, 0.0F));
}

auto EulerXYZFromQuat(const glm::quat &q) -> glm::vec3 {
  const glm::mat3 m(q);  // m[col][row]
  const float pitch = std::asin(std::clamp(-m[0][2], -1.0F, 1.0F));
  const float roll = std::atan2(m[1][2], m[2][2]);
  const float yaw = std::atan2(m[0][1], m[0][0]);
  return glm::vec3(roll, pitch, yaw);
}

// World matrix of a node, composed from the root down its parent chain.
auto WorldMatrixOf(const GltfScene &scene, std::int32_t node_index) -> glm::mat4 {
  std::vector<std::int32_t> chain;
  for (std::int32_t current = node_index; current >= 0;
       current = scene.nodes[static_cast<std::size_t>(current)].parent) {
    chain.push_back(current);
  }
  glm::mat4 world(1.0F);
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    world *= NodeLocalMatrix(scene.nodes[static_cast<std::size_t>(*it)]);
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
      || static_cast<std::size_t>(selected_node_) >= context.scene->nodes.size()) {
    ImGui::TextUnformatted("Select a node in the Scene tree.");
    ImGui::End();
    return;
  }
  GltfSceneNode &node = context.scene->nodes[static_cast<std::size_t>(selected_node_)];
  ImGui::PushID(selected_node_);
  if (ImGui::InputText("Name", inspector_name_, sizeof(inspector_name_))) {
    node.name = inspector_name_;
  }
  ImGui::Checkbox("Visible", &node.visible);
  ImGui::DragFloat3("Translation", node.translation, 0.05F);
  const glm::quat rotation(node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]);
  const glm::vec3 euler_deg = glm::degrees(EulerXYZFromQuat(rotation));
  float euler[3] = {euler_deg.x, euler_deg.y, euler_deg.z};
  if (ImGui::DragFloat3("Rotation (deg)", euler, 0.5F)) {
    const glm::quat updated =
        glm::normalize(QuatFromEulerXYZ(glm::radians(glm::vec3(euler[0], euler[1], euler[2]))));
    node.rotation[0] = updated.x;
    node.rotation[1] = updated.y;
    node.rotation[2] = updated.z;
    node.rotation[3] = updated.w;
  }
  ImGui::DragFloat3("Scale", node.scale, 0.01F);
  const glm::vec3 world_position(WorldMatrixOf(*context.scene, selected_node_)[3]);
  ImGui::Text("World: %.2f %.2f %.2f", world_position.x, world_position.y, world_position.z);
  if (ImGui::Button("Reset transform")) {
    std::memcpy(node.translation, node.initial_translation, sizeof(node.translation));
    std::memcpy(node.rotation, node.initial_rotation, sizeof(node.rotation));
    std::memcpy(node.scale, node.initial_scale, sizeof(node.scale));
  }
  ImGui::Separator();
  if (node.mesh >= 0 && static_cast<std::size_t>(node.mesh) < context.scene->meshes.size()) {
    const GltfMesh &mesh = context.scene->meshes[static_cast<std::size_t>(node.mesh)];
    ImGui::Text("Mesh: %s (%zu primitives)", mesh.name.empty() ? "<unnamed>" : mesh.name.c_str(),
                mesh.primitives.size());
    for (std::size_t i = 0; i < mesh.primitives.size(); ++i) {
      const GltfMeshPrimitive &primitive = mesh.primitives[i];
      const char *material_name = "<none>";
      if (primitive.material < context.scene->materials.size()) {
        const std::string &name = context.scene->materials[primitive.material].name;
        material_name = name.empty() ? "<unnamed>" : name.c_str();
      }
      ImGui::Text("  [%zu] %s - %u tris", i, material_name, primitive.index_count / 3);
    }
  } else {
    ImGui::TextUnformatted("No mesh attached.");
  }
  if (node.is_camera && selected_node_ == context.scene->camera_node) {
    ImGui::Text("Camera: fov %.1f deg, near %.3f, far %.1f",
                glm::degrees(context.scene->camera.yfov), context.scene->camera.znear,
                context.scene->camera.zfar);
  }
  ImGui::PopID();
  ImGui::End();
}

}  // namespace vkr
