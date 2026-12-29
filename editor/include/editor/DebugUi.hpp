#pragma once

#include <cstdint>
#include <functional>

#include "animation/AnimationSystem.hpp"
#include "asset/AssetRegistry.hpp"
#include "render/RenderTypes.hpp"
#include "runtime/CameraController.hpp"
#include "vkw/Device.hpp"
#include "vkw/Instance.hpp"
#include "world/World.hpp"

#include <entt/entt.hpp>
#include <volk.h>

struct SDL_Window;
union SDL_Event;
struct ImDrawData;

namespace vkr {

// Everything the editor UI needs to build one frame of widgets. The UI edits
// ECS components, camera/settings structs and animation state directly; engine
// actions that need runtime ownership (unloading assets) are injected as
// callbacks.
struct UiContext {
  World *world = nullptr;
  AssetRegistry *assets = nullptr;
  AnimationSystem *animation = nullptr;
  CameraState *camera = nullptr;
  RenderSettings *settings = nullptr;
  const FrameStats *stats = nullptr;
  const PassTimings *pass_timings = nullptr;
  bool wireframe_available = false;
  std::function<void()> on_reset_view;
  std::function<void()> on_frame_model;
  std::function<void(CameraMode)> on_set_camera_mode;
  std::function<void(AssetId)> on_unload_asset;
};

// Dear ImGui editor layer. Lives in the editor library (never linked by game
// targets); implements render::Overlay via ImGuiOverlay to decouple the
// renderer from ImGui/SDL.
class DebugUi final {
 public:
  DebugUi() = default;
  DebugUi(const DebugUi &) = delete;
  auto operator=(const DebugUi &) -> DebugUi & = delete;
  ~DebugUi() = default;

  auto Init(SDL_Window *window, const vkw::Device &device, VkFormat color_format,
            std::uint32_t image_count) -> bool;
  void Shutdown(const vkw::Device &device);

  void ProcessEvent(const SDL_Event &event);
  [[nodiscard]]
  auto WantCaptureMouse() const -> bool;
  [[nodiscard]]
  auto WantCaptureKeyboard() const -> bool;

  void PollDisplayScale(SDL_Window *window);

  void BeginFrame();
  void Build(const UiContext &context);
  void EndFrame();

  [[nodiscard]]
  auto Initialized() const -> bool {
    return initialized_;
  }
  [[nodiscard]]
  auto Visible() const -> bool {
    return visible_;
  }
  void SetVisible(bool visible) { visible_ = visible; }
  void ToggleVisible() { visible_ = !visible_; }

  [[nodiscard]]
  auto SelectedEntity() const -> entt::entity {
    return selected_entity_;
  }
  void ClearSelection() {
    selected_entity_ = entt::null;
    inspector_name_[0] = '\0';
  }

  [[nodiscard]]
  static auto DrawData() -> ImDrawData *;

 private:
  void ApplyDisplayScale(float new_scale);
  void BuildSceneWindow(const UiContext &context);
  void BuildInspectorWindow(const UiContext &context);
  void BuildAnimationWindow(const UiContext &context);
  void BuildDebugWindow(const UiContext &context);
  void BuildPerfWindow(const UiContext &context);
  void DrawEntityTree(const UiContext &context, entt::entity entity);
  void SelectEntity(const UiContext &context, entt::entity entity);

  VkDescriptorPool imgui_pool_ = VK_NULL_HANDLE;
  VkFormat imgui_color_format_ = VK_FORMAT_UNDEFINED;
  bool initialized_ = false;
  bool visible_ = true;
  bool show_demo_ = false;
  bool show_perf_ = false;
  entt::entity selected_entity_ = entt::null;
  char inspector_name_[256] = {};
  float ui_scale_ = 1.0F;
  float frame_history_[120] = {};
  std::uint32_t frame_history_count_ = 0;
  std::uint32_t frame_history_head_ = 0;
};

}  // namespace vkr
