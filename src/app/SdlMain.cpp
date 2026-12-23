#define SDL_MAIN_USE_CALLBACKS 1

#include "app/Renderer.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

namespace {

// Example executables preset a default scene through VKR_DEFAULT_MODEL_PATH
// (see examples/vintage_car/CMakeLists.txt); the plain renderer executable
// leaves it undefined and requires --model.
auto CreateRenderer() -> vkr::Renderer * {
#ifdef VKR_DEFAULT_MODEL_PATH
  return new vkr::Renderer(VKR_DEFAULT_MODEL_PATH);
#else
  return new vkr::Renderer();
#endif
}

auto ToSdlResult(vkr::Renderer::Result result) -> SDL_AppResult {
  switch (result) {
    case vkr::Renderer::Result::kContinue:
      return SDL_APP_CONTINUE;
    case vkr::Renderer::Result::kSuccess:
      return SDL_APP_SUCCESS;
    case vkr::Renderer::Result::kFailure:
      return SDL_APP_FAILURE;
  }
  return SDL_APP_FAILURE;
}

}  // namespace

auto SDL_AppInit(void **appstate, int argc, char **argv) -> SDL_AppResult {
  if (appstate == nullptr) {
    return SDL_APP_FAILURE;
  }
  *appstate = nullptr;

  auto *app = CreateRenderer();
  *appstate = app;
  return ToSdlResult(app->Init(argc, argv));
}

auto SDL_AppEvent(void *appstate, SDL_Event *event) -> SDL_AppResult {
  auto *app = static_cast<vkr::Renderer *>(appstate);
  if (app == nullptr) {
    return SDL_APP_FAILURE;
  }
  if (event == nullptr) {
    return SDL_APP_CONTINUE;
  }
  return ToSdlResult(app->HandleEvent(*event));
}

auto SDL_AppIterate(void *appstate) -> SDL_AppResult {
  auto *app = static_cast<vkr::Renderer *>(appstate);
  if (app == nullptr) {
    return SDL_APP_FAILURE;
  }
  return ToSdlResult(app->Iterate());
}

void SDL_AppQuit(void *appstate, SDL_AppResult result) {
  auto *app = static_cast<vkr::Renderer *>(appstate);
  if (app == nullptr) {
    return;
  }
  app->Shutdown(result == SDL_APP_SUCCESS);
  delete app;
}
