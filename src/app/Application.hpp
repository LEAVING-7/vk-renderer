#pragma once

#include <memory>
#include <string>

#include "app/Options.hpp"
#include "app/RenderContext.hpp"
#include "app/Renderer.hpp"
#include "scene/SceneAssets.hpp"

union SDL_Event;

namespace vkr {

// Application composition root: owns the shared RenderContext, outside-renderer
// scene loading/upload (SceneAssets) and the Renderer. Model parsing, GPU
// upload and drag-and-drop scene replacement happen here; Renderer only draws
// the externally provided scene assets.
class Application final {
 public:
  using Result = Renderer::Result;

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
  RenderContext context_;
  std::unique_ptr<SceneAssets> scene_;
  std::unique_ptr<Renderer> renderer_;
  bool initialized_ = false;
};

}  // namespace vkr
