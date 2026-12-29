#define SDL_MAIN_USE_CALLBACKS 1

#include "platform/App.hpp"

#include <memory>

#include "core/Log.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

namespace {

auto ToSdlResult(vkr::platform::AppResult result) -> SDL_AppResult {
  switch (result) {
    case vkr::platform::AppResult::kContinue:
      return SDL_APP_CONTINUE;
    case vkr::platform::AppResult::kSuccess:
      return SDL_APP_SUCCESS;
    case vkr::platform::AppResult::kFailure:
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
  // SDL video lifecycle belongs to the SDL entry point; Window/GpuContext
  // assume the video subsystem is initialized before they are created.
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    vkr::log::Error("SDL_Init(SDL_INIT_VIDEO) failed: {}", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  std::unique_ptr<vkr::platform::App> app = vkr::platform::CreateApp(argc, argv);
  if (!app) {
    return SDL_APP_FAILURE;
  }
  const SDL_AppResult init_result = ToSdlResult(app->Init());
  if (init_result == SDL_APP_FAILURE) {
    app->Shutdown(false);
    return SDL_APP_FAILURE;
  }
  *appstate = app.release();
  return init_result;
}

auto SDL_AppEvent(void *appstate, SDL_Event *event) -> SDL_AppResult {
  auto *app = static_cast<vkr::platform::App *>(appstate);
  if (app == nullptr) {
    return SDL_APP_FAILURE;
  }
  if (event == nullptr) {
    return SDL_APP_CONTINUE;
  }
  return ToSdlResult(app->Event(*event));
}

auto SDL_AppIterate(void *appstate) -> SDL_AppResult {
  auto *app = static_cast<vkr::platform::App *>(appstate);
  if (app == nullptr) {
    return SDL_APP_FAILURE;
  }
  return ToSdlResult(app->Iterate());
}

void SDL_AppQuit(void *appstate, SDL_AppResult result) {
  auto *app = static_cast<vkr::platform::App *>(appstate);
  if (app == nullptr) {
    return;
  }
  app->Shutdown(result == SDL_APP_SUCCESS);
  delete app;
}
