#include "app/Application.hpp"

#include <utility>

#include "core/Log.hpp"

#include <SDL3/SDL.h>

namespace vkr {

Application::Application(Options options) : options_(std::move(options)) {}

Application::~Application() { Shutdown(false); }

auto Application::Init() -> Result {
  if (!context_.Init(options_.screenshot)) {
    return Result::kFailure;
  }

  auto assets = std::make_unique<SceneAssets>();
  if (!assets->LoadCpu(options_.model_path)) {
    return Result::kFailure;
  }
  if (!assets->Upload(context_.Device(), context_.Allocator(), context_.Uploader(),
                      context_.Bindless(), context_.MaterialLayout())) {
    vkr::log::Error("scene upload failed for '{}'", options_.model_path);
    return Result::kFailure;
  }
  scene_ = std::move(assets);

  renderer_ = std::make_unique<Renderer>(options_, context_);
  if (renderer_->Init(*scene_) != Result::kContinue) {
    return Result::kFailure;
  }
  initialized_ = true;
  return Result::kContinue;
}

auto Application::Iterate() -> Result {
  if (!initialized_ || renderer_ == nullptr) {
    return Result::kFailure;
  }
  return renderer_->Iterate();
}

auto Application::HandleEvent(const SDL_Event &event) -> Result {
  if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {
    // SDL3 drop strings are temporary-linked memory owned by SDL: copy the
    // path immediately before handing it to the loader.
    const std::string path(event.drop.data);
    return ReloadScene(path) ? Result::kContinue : Result::kFailure;
  }
  if (renderer_ == nullptr) {
    return Result::kFailure;
  }
  return renderer_->HandleEvent(event);
}

auto Application::ReloadScene(const std::string &path) -> bool {
  // Parse first so a bad file leaves the current scene untouched.
  auto new_assets = std::make_unique<SceneAssets>();
  if (!new_assets->LoadCpu(path)) {
    vkr::log::Error("keeping the current scene ('{}' failed to load)", path);
    return false;
  }

  context_.Device()->vkDeviceWaitIdle(context_.Device().Handle());
  if (scene_ != nullptr) {
    scene_->Shutdown(context_.Bindless());
    scene_.reset();
  }
  context_.Bindless().Clear();

  if (!new_assets->Upload(context_.Device(), context_.Allocator(), context_.Uploader(),
                          context_.Bindless(), context_.MaterialLayout())) {
    vkr::log::Error("scene upload failed for '{}'", path);
    return false;
  }
  if (!renderer_->SetScene(*new_assets)) {
    return false;
  }
  options_.model_path = path;
  scene_ = std::move(new_assets);
  return true;
}

void Application::Shutdown(bool success) {
  if (renderer_ != nullptr) {
    renderer_->Shutdown(success && initialized_);
    renderer_.reset();
  }
  if (scene_ != nullptr) {
    if (context_) {
      scene_->Shutdown(context_.Bindless());
    }
    scene_.reset();
  }
  context_.Shutdown();
  initialized_ = false;
}

}  // namespace vkr
