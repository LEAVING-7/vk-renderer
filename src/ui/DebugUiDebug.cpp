#include <algorithm>
#include <cstddef>
#include <string>

#include "core/MathUtil.hpp"
#include "ui/DebugUi.hpp"

#include <imgui.h>

namespace vkr {

void DebugUi::BuildDebugWindow(const UiContext &context) {
  ImGui::SetNextWindowPos(ImVec2(320.0F, 10.0F), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("vk-renderer debug", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    return;
  }
  // Keep the auto-sized window narrow so it does not cover the inspector.
  ImGui::PushItemWidth(120.0F);
  const FrameStats stats = context.stats != nullptr ? *context.stats : FrameStats{};
  const double fps = stats.frame_ms > 0.0 ? 1000.0 / stats.frame_ms : 0.0;
  // Filename only, so the full (potentially long) path does not stretch the
  // auto-sized window.
  std::string model_name = "<none>";
  if (context.scene != nullptr) {
    const std::string &path = context.scene->source_path;
    const std::size_t slash = path.find_last_of("/\\");
    model_name = slash == std::string::npos ? path : path.substr(slash + 1);
  }
  ImGui::Text("model: %s", model_name.c_str());
  ImGui::Text("%.1f FPS (%.2f ms)  presented: %llu", fps, stats.frame_ms,
              static_cast<unsigned long long>(stats.frames_presented));
  frame_history_[frame_history_head_] = stats.last_frame_ms;
  frame_history_head_ = (frame_history_head_ + 1) % 120;
  frame_history_count_ = std::min(frame_history_count_ + 1, 120U);
  const std::uint32_t graph_offset = frame_history_count_ == 120 ? frame_history_head_ : 0;
  float graph_max = 16.667F;  // at least 60 Hz
  for (std::uint32_t i = 0; i < frame_history_count_; ++i) {
    graph_max = std::max(graph_max, frame_history_[i]);
  }
  ImGui::PlotLines("frame ms", frame_history_, static_cast<int>(frame_history_count_),
                   static_cast<int>(graph_offset), nullptr, 0.0F, graph_max, ImVec2(0.0F, 60.0F));
  if (context.scene != nullptr) {
    std::size_t primitive_count = 0;
    for (const GltfMesh &mesh : context.scene->meshes) {
      primitive_count += mesh.primitives.size();
    }
    ImGui::Text("nodes: %zu  meshes: %zu  primitives: %zu", context.scene->nodes.size(),
                context.scene->meshes.size(), primitive_count);
    ImGui::Text("materials: %zu  textures: %zu", context.scene->materials.size(),
                context.scene->textures.size());
    ImGui::Text("vertices: %zu  triangles: %u (draw calls: %u)", context.scene->vertices.size(),
                stats.triangles, stats.draw_calls);
    if (context.scene->skipped_primitives > 0) {
      ImGui::Text("skipped primitives: %u", context.scene->skipped_primitives);
    }
  }
  ImGui::Separator();
  ImGui::TextUnformatted("Camera");
  CameraState &camera = *context.camera;
  if (ImGui::RadioButton("Orbit", camera.mode == CameraMode::kOrbit)
      && context.on_set_camera_mode) {
    context.on_set_camera_mode(CameraMode::kOrbit);
  }
  ImGui::SameLine();
  if (ImGui::RadioButton("FPS", camera.mode == CameraMode::kFps) && context.on_set_camera_mode) {
    context.on_set_camera_mode(CameraMode::kFps);
  }
  if (ImGui::Button("Reset view (glTF camera)") && context.on_reset_view) {
    context.on_reset_view();
  }
  ImGui::SameLine();
  if (ImGui::Button("Frame model") && context.on_frame_model) {
    context.on_frame_model();
  }
  if (camera.mode == CameraMode::kOrbit) {
    ImGui::TextUnformatted("LMB orbit, RMB pan, wheel zoom");
    ImGui::Checkbox("Auto-rotate", &context.settings->auto_rotate);
    if (context.settings->auto_rotate) {
      ImGui::SliderFloat("rotate speed", &context.settings->rotate_speed, 1.0F, 360.0F,
                         "%.0f deg/s");
    }
    ImGui::SliderFloat("distance", &camera.distance, 0.05F, 1000.0F, "%.2f");
    float azimuth_deg = camera.azimuth * 180.0F / kPi;
    if (ImGui::SliderFloat("azimuth", &azimuth_deg, -180.0F, 360.0F, "%.1f deg")) {
      camera.azimuth = azimuth_deg * kPi / 180.0F;
    }
    float polar_deg = camera.polar * 180.0F / kPi;
    if (ImGui::SliderFloat("polar", &polar_deg, 1.0F, 179.0F, "%.1f deg")) {
      camera.polar = polar_deg * kPi / 180.0F;
    }
    ImGui::SetNextItemWidth(210.0F);
    ImGui::InputFloat3("target", camera.target);
  } else {
    ImGui::TextUnformatted("Drag LMB/RMB to look, WASD move, Q/E down/up, Shift fast");
    float yaw_deg = camera.yaw * 180.0F / kPi;
    if (ImGui::SliderFloat("yaw", &yaw_deg, -180.0F, 180.0F, "%.1f deg")) {
      camera.yaw = yaw_deg * kPi / 180.0F;
    }
    float pitch_deg = camera.pitch * 180.0F / kPi;
    if (ImGui::SliderFloat("pitch", &pitch_deg, -89.0F, 89.0F, "%.1f deg")) {
      camera.pitch = pitch_deg * kPi / 180.0F;
    }
    ImGui::SliderFloat("move speed", &camera.move_speed, 0.1F, 200.0F, "%.2f");
    ImGui::SetNextItemWidth(210.0F);
    ImGui::InputFloat3("position", camera.position);
  }
  ImGui::Separator();
  ImGui::TextUnformatted("Lighting");
  LightingState &lighting = *context.lighting;
  ImGui::SliderFloat("light azimuth", &lighting.azimuth_deg, -180.0F, 360.0F, "%.0f deg");
  ImGui::SliderFloat("light elevation", &lighting.elevation_deg, -5.0F, 90.0F, "%.0f deg");
  ImGui::SliderFloat("light intensity", &lighting.intensity, 0.0F, 10.0F, "%.2f");
  ImGui::SliderFloat("exposure", &lighting.exposure, 0.05F, 4.0F, "%.2f");
  ImGui::SliderFloat("env intensity", &lighting.env_intensity, 0.0F, 3.0F, "%.2f");
  ImGui::Separator();
  ImGui::TextUnformatted("Rendering");
  RenderSettings &settings = *context.settings;
  ImGui::Checkbox("Shadows", &settings.shadow_enabled);
  if (ImGui::RadioButton("Draw: indirect", settings.indirect_draw)) {
    settings.indirect_draw = true;
  }
  ImGui::SameLine();
  if (ImGui::RadioButton("Draw: instanced", !settings.indirect_draw)) {
    settings.indirect_draw = false;
  }
  if (ImGui::Button("Capture screenshot (PPM)")) {
    settings.capture_screenshot = true;
  }
  ImGui::Checkbox("VSync", &settings.vsync);
  ImGui::Checkbox("ImGui demo window", &show_demo_);
  ImGui::Checkbox("Perf passes", &show_perf_);
  if (context.wireframe_available) {
    ImGui::Checkbox("wireframe", &settings.wireframe);
  } else {
    ImGui::TextUnformatted("wireframe: pipeline creation failed");
  }
  static constexpr const char *kDebugViewNames[] = {"Lit (PBR)", "Base color", "World normals",
                                                    "Metallic",  "Roughness",  "UV checker"};
  ImGui::SetNextItemWidth(190.0F);
  ImGui::Combo("Debug view", &settings.debug_mode, kDebugViewNames, IM_ARRAYSIZE(kDebugViewNames));
  ImGui::SetNextItemWidth(190.0F);
  ImGui::ColorEdit3("clear color", settings.clear_color);
  ImGui::Text("UI scale: %.2f (window display scale)", ui_scale_);
  ImGui::TextUnformatted("C: switch camera   F1: toggle UI   ESC: quit");
  ImGui::PopItemWidth();
  ImGui::End();
}

}  // namespace vkr
