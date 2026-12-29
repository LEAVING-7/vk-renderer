#include "editor/DebugUi.hpp"

#include <imgui.h>

namespace vkr {

void DebugUi::BuildPerfWindow(const UiContext &context) {
  ImGui::SetNextWindowPos(ImVec2(320.0F, 470.0F), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Perf (GPU passes)", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    return;
  }
  const PassTimings *timings = context.pass_timings;
  if (timings == nullptr || !timings->valid) {
    ImGui::TextUnformatted("Collecting GPU timestamps...");
    ImGui::End();
    return;
  }
  const auto row = [](const char *name, float ms) {
    ImGui::Text("%-13s %6.2f ms", name, ms);
    ImGui::SameLine(150.0F);
    ImGui::ProgressBar(ms / 16.667F, ImVec2(120.0F, 0.0F), "");
  };
  row("Cull", timings->cull_ms);
  row("Shadow", timings->shadow_ms);
  row("Hi-Z", timings->hiz_ms);
  row("GBuffer", timings->gbuffer_ms);
  row("AO", timings->ao_ms);
  row("Lighting", timings->lighting_ms);
  row("Transparency", timings->transparency_ms);
  row("Tonemap", timings->tonemap_ms);
  row("UI", timings->ui_ms);
  ImGui::Separator();
  ImGui::Text("GPU total     %6.2f ms", timings->total_ms);
  if (context.stats != nullptr) {
    ImGui::Text("Frame (CPU)   %6.2f ms", context.stats->last_frame_ms);
  }
  ImGui::End();
}

}  // namespace vkr
