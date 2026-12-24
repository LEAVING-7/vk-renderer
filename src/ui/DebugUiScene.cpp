#include <algorithm>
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
  if (ImGui::Button("Add instance")) {
    const float spacing = std::max(context.scene->FitMax().x - context.scene->FitMin().x, 1.0F);
    Transform root;
    root.translation.x = spacing * 1.15F * static_cast<float>(context.scene->InstanceCount());
    context.scene->AppendInstance(root);
  }
  ImGui::SameLine();
  ImGui::Text("%zu instance(s)", context.scene->InstanceCount());
  const SceneNodes &nodes = context.scene->Nodes();
  for (std::size_t i = 0; i < nodes.parent.size(); ++i) {
    if (nodes.parent[i] < 0) {
      DrawNodeTree(context, static_cast<std::int32_t>(i));
    }
  }
  ImGui::End();
}

void DebugUi::DrawNodeTree(const UiContext &context, std::int32_t node_index) {
  const SceneNodes &nodes = context.scene->Nodes();
  const auto index = static_cast<std::size_t>(node_index);
  const std::string &name = nodes.names[index];
  std::string label = name.empty() ? "Node #" + std::to_string(node_index) : name;
  if (context.scene->IsCameraNode(node_index)) {
    label += " [camera]";
  }
  const bool selected = selected_node_ == node_index;
  bool open = false;
  if (!nodes.children[index].empty()) {
    const ImGuiTreeNodeFlags flags = selected ? ImGuiTreeNodeFlags_Selected : 0;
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
  bool visible = context.scene->NodeVisible(node_index);
  if (ImGui::Checkbox("##visible", &visible)) {
    context.scene->SetNodeVisible(node_index, visible);
  }
  ImGui::PopID();
  if (open) {
    for (const std::int32_t child : nodes.children[index]) {
      DrawNodeTree(context, child);
    }
    ImGui::TreePop();
  }
}

}  // namespace vkr
