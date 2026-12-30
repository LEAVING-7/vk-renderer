#include <algorithm>
#include <cstddef>
#include <string>

#include "core/MathUtil.hpp"
#include "editor/DebugUi.hpp"

#include <imgui.h>

namespace vkr {

void DebugUi::BuildDebugWindow(const UiContext &context) {
  ImGui::SetNextWindowPos(ImVec2(320.0F, 10.0F), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("vk-renderer debug", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::End();
    return;
  }
  ImGui::PushItemWidth(120.0F);
  const FrameStats stats = context.stats != nullptr ? *context.stats : FrameStats{};
  const double fps = stats.frame_ms > 0.0 ? 1000.0 / stats.frame_ms : 0.0;
  std::string model_name = "<none>";
  if (context.assets != nullptr) {
    for (const AssetId asset : context.assets->ModelIds()) {
      if (context.assets->State(asset) != AssetState::kReady) {
        continue;
      }
      const std::string *path = context.assets->ModelPath(asset);
      if (path != nullptr) {
        const std::size_t slash = path->find_last_of("/\\");
        model_name = slash == std::string::npos ? *path : path->substr(slash + 1);
        break;
      }
    }
  }
  ImGui::Text("model: %s", model_name.c_str());
  ImGui::Text("%.1f FPS (%.2f ms)  presented: %llu", fps, stats.frame_ms,
              static_cast<unsigned long long>(stats.frames_presented));
  frame_history_[frame_history_head_] = stats.last_frame_ms;
  frame_history_head_ = (frame_history_head_ + 1) % 120;
  frame_history_count_ = std::min(frame_history_count_ + 1, 120U);
  const std::uint32_t graph_offset = frame_history_count_ == 120 ? frame_history_head_ : 0;
  float graph_max = 16.667F;
  for (std::uint32_t i = 0; i < frame_history_count_; ++i) {
    graph_max = std::max(graph_max, frame_history_[i]);
  }
  ImGui::PlotLines("frame ms", frame_history_, static_cast<int>(frame_history_count_),
                   static_cast<int>(graph_offset), nullptr, 0.0F, graph_max, ImVec2(0.0F, 60.0F));
  if (context.world != nullptr && context.assets != nullptr) {
    std::size_t vertices = 0;
    std::size_t primitives = 0;
    std::size_t materials = 0;
    std::size_t textures = 0;
    const auto asset_ids = context.assets->ModelIds();
    for (const AssetId asset : asset_ids) {
      const ModelData *model = context.assets->Model(asset);
      if (model == nullptr) {
        continue;
      }
      for (const Mesh &mesh : model->meshes) {
        for (const MeshPrimitive &primitive : mesh.primitives) {
          vertices += primitive.vertex_count;
        }
        primitives += mesh.primitives.size();
      }
      materials += model->materials.size();
      textures += model->textures.size();
    }
    ImGui::Text("assets: %zu  entities: %zu", asset_ids.size(),
                context.world->Registry().view<LocalTransform>().size());
    ImGui::Text("meshes-prims: %zu  materials: %zu  textures: %zu", primitives, materials,
                textures);
    ImGui::Text("vertices: %zu  triangles: %u", vertices, stats.triangles);
    ImGui::Text("visible draw calls: %u", stats.draw_calls);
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
  DirectionalLight *primary_light = nullptr;
  std::size_t point_lights = 0;
  std::size_t spot_lights = 0;
  if (context.world != nullptr) {
    for (const entt::entity entity : context.world->Registry().view<DirectionalLight>()) {
      primary_light = &context.world->Registry().get<DirectionalLight>(entity);
      break;
    }
    point_lights = context.world->Registry().view<PointLight>().size();
    spot_lights = context.world->Registry().view<SpotLight>().size();
  }
  if (primary_light != nullptr) {
    ImGui::SliderFloat("light azimuth", &primary_light->azimuth_deg, -180.0F, 360.0F, "%.0f deg");
    ImGui::SliderFloat("light elevation", &primary_light->elevation_deg, -5.0F, 90.0F, "%.0f deg");
    ImGui::SliderFloat("light intensity", &primary_light->intensity, 0.0F, 20.0F, "%.2f");
  } else {
    ImGui::TextUnformatted("No directional light entity.");
  }
  ImGui::Text("%zu point, %zu spot lights (add in Scene window)", point_lights, spot_lights);
  ImGui::Checkbox("Clustered local lights", &context.settings->quality.clustered_lights);
  ImGui::SliderFloat("exposure", &context.settings->environment.exposure, 0.05F, 4.0F, "%.2f");
  ImGui::SliderFloat("env intensity", &context.settings->environment.env_intensity, 0.0F, 3.0F,
                     "%.2f");
  ImGui::Separator();
  ImGui::TextUnformatted("Rendering");
  RenderSettings &settings = *context.settings;
  ImGui::Checkbox("Sky background", &settings.environment.sky_enabled);
  if (settings.environment.sky_enabled) {
    ImGui::SliderFloat("sky intensity", &settings.environment.sky_intensity, 0.0F, 3.0F, "%.2f");
  }
  ImGui::Checkbox("Bloom", &settings.environment.bloom_enabled);
  if (settings.environment.bloom_enabled) {
    ImGui::SliderFloat("bloom threshold", &settings.environment.bloom_threshold, 0.0F, 5.0F,
                       "%.2f");
    ImGui::SliderFloat("bloom intensity", &settings.environment.bloom_intensity, 0.0F, 1.0F,
                       "%.2f");
  }
  ImGui::Checkbox("TAA", &settings.quality.taa_enabled);
  if (settings.quality.taa_enabled) {
    ImGui::SliderFloat("TAA blend", &settings.quality.taa_blend, 0.02F, 0.5F, "%.2f");
  }
  ImGui::Checkbox("Shadows (CSM)", &settings.quality.shadow_enabled);
  ImGui::Checkbox("Hi-Z occlusion cull", &settings.quality.occlusion_culling);
  if (ImGui::Button("Capture screenshot (PPM)")) {
    settings.debug.capture_screenshot = true;
  }
  ImGui::Checkbox("VSync", &settings.vsync);
  ImGui::Checkbox("ImGui demo window", &show_demo_);
  ImGui::Checkbox("Perf passes", &show_perf_);
  if (context.wireframe_available) {
    ImGui::Checkbox("wireframe", &settings.debug.wireframe);
  } else {
    ImGui::TextUnformatted("wireframe: pipeline creation failed");
  }
  static constexpr const char *kDebugViewNames[] = {"Lit (PBR)",      "Base color", "World normals",
                                                    "Metallic",       "Roughness",  "Checker",
                                                    "Shadow cascades"};
  ImGui::SetNextItemWidth(190.0F);
  ImGui::Combo("Debug view", &settings.debug.debug_mode, kDebugViewNames,
               IM_ARRAYSIZE(kDebugViewNames));
  ImGui::SetNextItemWidth(190.0F);
  ImGui::ColorEdit3("clear color", settings.environment.clear_color);
  ImGui::Text("UI scale: %.2f (window display scale)", ui_scale_);
  ImGui::TextUnformatted("C: switch camera   F1: toggle UI   ESC: quit");
  ImGui::PopItemWidth();
  ImGui::End();
}

}  // namespace vkr
