#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "animation/AnimationSystem.hpp"
#include "asset/AssetRegistry.hpp"
#include "editor/DebugUi.hpp"
#include "editor/ImGuiOverlay.hpp"
#include "Options.hpp"
#include "input/Input.hpp"
#include "render/RenderTypes.hpp"
#include "runtime/CameraController.hpp"
#include "runtime/Engine.hpp"
#include "world/World.hpp"

#include <entt/entt.hpp>

union SDL_Event;

namespace vkr {

// Viewer composition root: builds the editor application on top of runtime::Engine
// (window/GPU/assets/ECS world/render world/renderer), owns the camera rig,
// ImGui editor layer and input routing. The engine itself has no SDL event or
// editor dependencies.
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
  auto AddModel(const std::string &path) -> bool;
  auto EnsureCameraEntity() -> void;
  auto MakeUiContext() -> UiContext;

  Options options_;
  Engine engine_;
  DebugUi ui_;
  ImGuiOverlay overlay_;
  CameraController camera_;
  InputRouter input_;
  entt::entity camera_entity_ = entt::null;
  std::vector<InstanceHandle> outlines_;

  std::uint64_t last_ticks_ns_ = 0;
  bool initialized_ = false;
};

}  // namespace vkr
