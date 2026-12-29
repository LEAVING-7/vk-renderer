#include <algorithm>
#include <cstddef>

#include "editor/DebugUi.hpp"

#include <imgui.h>

namespace vkr {

void DebugUi::BuildAnimationWindow(const UiContext &context) {
  ImGui::SetNextWindowPos(ImVec2(10.0F, 440.0F), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(300.0F, 0.0F), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Animation", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    return;
  }
  if (context.animation == nullptr || context.assets == nullptr || context.world == nullptr) {
    ImGui::TextUnformatted("No animation system.");
    ImGui::End();
    return;
  }
  AnimationState &animation = context.animation->State();
  const ModelData *model = context.assets->Model(context.animation->ActiveAsset());
  if (model == nullptr || model->animations.empty()) {
    ImGui::TextUnformatted("No animations in active asset.");
    ImGui::End();
    return;
  }
  const auto &animations = model->animations;
  const char *current_name = "<none>";
  if (animation.current >= 0 && static_cast<std::size_t>(animation.current) < animations.size()) {
    const std::string &name = animations[static_cast<std::size_t>(animation.current)].name;
    current_name = name.empty() ? "<unnamed>" : name.c_str();
  }
  if (ImGui::BeginCombo("Animation", current_name)) {
    if (ImGui::Selectable("<none>", animation.current < 0)) {
      animation.current = -1;
      animation.playing = false;
    }
    for (std::size_t i = 0; i < animations.size(); ++i) {
      const Animation &entry = animations[i];
      const char *label = entry.name.empty() ? "<unnamed>" : entry.name.c_str();
      if (ImGui::Selectable(label, animation.current == static_cast<std::int32_t>(i))) {
        animation.current = static_cast<std::int32_t>(i);
        animation.time = 0.0F;
        animation.playing = false;
      }
    }
    ImGui::EndCombo();
  }
  if (animation.current >= 0 && static_cast<std::size_t>(animation.current) < animations.size()) {
    const Animation &selected = animations[static_cast<std::size_t>(animation.current)];
    if (ImGui::Button(animation.playing ? "Pause" : "Play")) {
      if (!animation.playing && animation.time >= selected.duration) {
        animation.time = 0.0F;
      }
      animation.playing = !animation.playing;
    }
    ImGui::SameLine();
    ImGui::Text("%.2f / %.2f s", animation.time, selected.duration);
    ImGui::SliderFloat("##time", &animation.time, 0.0F, std::max(selected.duration, 0.001F),
                       "%.2f s");
    ImGui::SliderFloat("speed", &animation.speed, 0.1F, 3.0F, "%.2fx");
    ImGui::Checkbox("Loop", &animation.loop);
  } else {
    ImGui::TextUnformatted("Select an animation to play or scrub.");
  }
  if (ImGui::Button("Reset pose")) {
    context.world->ResetPose();
    animation.current = -1;
    animation.playing = false;
    animation.time = 0.0F;
  }
  ImGui::End();
}

}  // namespace vkr
