#pragma once

#include <cstdint>
#include <functional>

#include "core/AppState.hpp"
#include "scene/GltfLoader.hpp"
#include "vkw/Device.hpp"
#include "vkw/Instance.hpp"

#include <volk.h>

struct SDL_Window;
union SDL_Event;
struct ImDrawData;

namespace vkr {

// Everything the UI needs to build one frame of widgets. Pointers (not
// references) keep the struct easy to fill per frame; fields the UI edits
// are written through immediately.
struct UiContext {
  GltfScene *scene = nullptr;
  CameraState *camera = nullptr;
  LightingState *lighting = nullptr;
  RenderSettings *settings = nullptr;
  AnimationState *animation = nullptr;
  const FrameStats *stats = nullptr;
  const PassTimings *pass_timings = nullptr;
  bool wireframe_available = false;
  // Invoked by the debug window's reset-view button (owned by the renderer).
  std::function<void()> on_reset_view;
  // Invoked by the frame-model button; fits the orbit camera to the scene.
  std::function<void()> on_frame_model;
  // Invoked when the user picks a camera mode in the UI; the renderer
  // converts the camera state so the view is preserved across the switch.
  std::function<void(CameraMode)> on_set_camera_mode;
};

// Dear ImGui debug overlay, fully separated from the renderer: it owns the
// ImGui context/backends, the scene-tree selection, and all widget code. The
// renderer only forwards SDL events, polls the display scale, calls
// BeginFrame/Build/EndFrame around its own recording, and submits the draw
// data with ImGui_ImplVulkan_RenderDrawData. Porting the UI to another
// windowing layer only touches this class.
class DebugUi final {
 public:
  DebugUi() = default;
  DebugUi(const DebugUi &) = delete;
  auto operator=(const DebugUi &) -> DebugUi & = delete;
  // No implicit teardown: call Shutdown() with a live device (the renderer
  // does so before device creation/destruction boundaries).
  ~DebugUi() = default;

  // Creates the ImGui context, the SDL3/Vulkan backends (dynamic rendering),
  // its descriptor pool, and applies the window's initial display scale.
  auto Init(SDL_Window *window, const vkw::Device &device, VkFormat color_format,
            std::uint32_t image_count) -> bool;
  void Shutdown(const vkw::Device &device);

  // Forwards an SDL event to the SDL3 backend. Call for every event before
  // the renderer's own event handling.
  void ProcessEvent(const SDL_Event &event);
  [[nodiscard]]
  auto WantCaptureMouse() const -> bool;
  [[nodiscard]]
  auto WantCaptureKeyboard() const -> bool;

  // Rescales the style/fonts when the window's display content scale changed
  // (call once per frame before BeginFrame).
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

  // Selected scene node for the renderer's highlight pass (-1 = none).
  [[nodiscard]]
  auto SelectedNode() const -> std::int32_t {
    return selected_node_;
  }

  void ClearSelection() {
    selected_node_ = -1;
    inspector_name_[0] = '\0';
  }

  // Draw data to submit after EndFrame (valid only inside the frame).
  [[nodiscard]]
  static auto DrawData() -> ImDrawData *;

 private:
  void ApplyDisplayScale(float new_scale);
  void BuildSceneWindow(const UiContext &context);
  void BuildInspectorWindow(const UiContext &context);
  void BuildAnimationWindow(const UiContext &context);
  void BuildDebugWindow(const UiContext &context);
  void BuildPerfWindow(const UiContext &context);
  void DrawNodeTree(const UiContext &context, std::int32_t node_index);
  void SelectNode(const UiContext &context, std::int32_t node_index);

  // The backend calls through volk's global function pointers; the renderer
  // (via vkwrap) only filled its own dispatch tables, so Init loads the
  // globals for this instance/device.
  VkDescriptorPool imgui_pool_ = VK_NULL_HANDLE;
  VkFormat imgui_color_format_ = VK_FORMAT_UNDEFINED;
  bool initialized_ = false;
  bool visible_ = true;
  bool show_demo_ = false;
  bool show_perf_ = false;
  std::int32_t selected_node_ = -1;
  char inspector_name_[256] = {};
  float ui_scale_ = 1.0F;
  // Ring buffer of raw frame times for the debug window's graph.
  float frame_history_[120] = {};
  std::uint32_t frame_history_count_ = 0;
  std::uint32_t frame_history_head_ = 0;
};

}  // namespace vkr
