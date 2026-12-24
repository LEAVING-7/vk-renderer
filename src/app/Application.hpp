#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "app/InputRouter.hpp"
#include "app/Options.hpp"
#include "gpu/GpuContext.hpp"
#include "platform/Window.hpp"
#include "render/RenderScene.hpp"
#include "render/Renderer.hpp"
#include "scene/AnimationPlayer.hpp"
#include "scene/CameraController.hpp"
#include "scene/Light.hpp"
#include "scene/Scene.hpp"
#include "ui/DebugUi.hpp"

union SDL_Event;

namespace vkr {

// Composition root: owns the window, GPU context, model asset, runtime scene,
// GPU render scene, camera/animation/UI state and the input router. Renderer
// only receives a FrameInput snapshot; it never handles SDL events or builds
// UI.
class Application final {
 public:
  enum class Result { kContinue, kSuccess, kFailure };

  explicit Application(Options options);
  Application(const Application &) = delete;
  auto operator=(const Application &) -> Application & = delete;
  ~Application();

  auto Init() -> Result;
  auto Iterate() -> Result;
  auto HandleEvent(const SDL_Event &event) -> Result;
  void Shutdown(bool success);

 private:
  auto ReloadScene(const std::string &path) -> bool;

  Options options_;
  Window window_;
  GpuContext context_;
  std::shared_ptr<const ModelData> model_;
  std::unique_ptr<Scene> scene_;
  std::shared_ptr<RenderScene> render_scene_;
  std::unique_ptr<Renderer> renderer_;

  DebugUi ui_;
  CameraController camera_;
  AnimationPlayer animation_;
  InputRouter input_;
  LightingState lighting_;
  RenderSettings settings_;

  double elapsed_seconds_ = 0.0;
  std::uint64_t last_ticks_ns_ = 0;
  bool initialized_ = false;
};

}  // namespace vkr
