#include <cstddef>
#include <string>

#include "ui/DebugUi.hpp"

#include <imgui.h>

namespace vkr {

void DebugUi::BuildSceneWindow(const UiContext &context) {
  ImGui::SetNextWindowPos(ImVec2(10.0F, 10.0F), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(300.0F, 420.0F), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Scene", nullptr)) {
    ImGui::End();
    return;
  }
  if (context.scene == nullptr) {
    ImGui::TextUnformatted("No scene loaded.");
    ImGui::End();
    return;
  }
  for (std::size_t i = 0; i < context.scene->nodes.size(); ++i) {
    if (context.scene->nodes[i].parent < 0) {
      DrawNodeTree(context, static_cast<std::int32_t>(i));
    }
  }
  ImGui::End();
}

void DebugUi::DrawNodeTree(const UiContext &context, std::int32_t node_index) {
  const GltfSceneNode &node = context.scene->nodes[static_cast<std::size_t>(node_index)];
  std::string label = node.name.empty() ? "Node #" + std::to_string(node_index) : node.name;
  if (node.is_camera) {
    label += " [camera]";
  }
  const bool selected = selected_node_ == node_index;
  bool open = false;
  if (!node.children.empty()) {
    const ImGuiTreeNodeFlags flags = selected ? ImGuiTreeNodeFlags_Selected : 0;
    // Expand the whole hierarchy on first show so the full tree is visible.
    ImGui::SetNextItemOpen(true, ImGuiCond_Once);
    open = ImGui::TreeNodeEx(label.c_str(), flags);
    if (ImGui::IsItemClicked(0)) {
      SelectNode(context, node_index);
    }
  } else if (ImGui::Selectable(label.c_str(), selected)) {
    SelectNode(context, node_index);
  }
  ImGui::SameLine();
  ImGui::PushID(node_index);
  ImGui::Checkbox("##visible", &const_cast<GltfSceneNode &>(node).visible);
  ImGui::PopID();
  if (open) {
    for (const std::int32_t child : node.children) {
      DrawNodeTree(context, child);
    }
    ImGui::TreePop();
  }
}

}  // namespace vkr
