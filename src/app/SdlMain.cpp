#define SDL_MAIN_USE_CALLBACKS 1

#include <optional>
#include <utility>

#include "app/Application.hpp"
#include "app/Options.hpp"
#include "core/Log.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

namespace {

// Example executables preset a default scene through VKR_DEFAULT_MODEL_PATH
// (see examples/vintage_car/CMakeLists.txt); the plain renderer executable
// leaves it undefined and requires --model.
auto ParseStartupOptions(int argc, char **argv) -> std::optional<vkr::Options> {
#ifdef VKR_DEFAULT_MODEL_PATH
  return vkr::ParseOptions(argc, argv, VKR_DEFAULT_MODEL_PATH);
#else
  return vkr::ParseOptions(argc, argv);
#endif
}

auto ToSdlResult(vkr::Application::Result result) -> SDL_AppResult {
  switch (result) {
    case vkr::Application::Result::kContinue:
      return SDL_APP_CONTINUE;
    case vkr::Application::Result::kSuccess:
      return SDL_APP_SUCCESS;
    case vkr::Application::Result::kFailure:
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

  // SDL video lifecycle belongs to the SDL entry point; RenderContext assumes
  // the video subsystem is initialized before creating the window/device.
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    vkr::log::Error("SDL_Init(SDL_INIT_VIDEO) failed: {}", SDL_GetError());
    return SDL_APP_FAILURE;
  }

  auto options = ParseStartupOptions(argc, argv);
  if (!options.has_value()) {
    return SDL_APP_FAILURE;
  }
  auto *app = new vkr::Application(std::move(*options));
  *appstate = app;
  const SDL_AppResult init_result = ToSdlResult(app->Init());
  if (init_result == SDL_APP_FAILURE) {
    app->Shutdown(false);
    delete app;
    *appstate = nullptr;
  }
  return init_result;
}

auto SDL_AppEvent(void *appstate, SDL_Event *event) -> SDL_AppResult {
  auto *app = static_cast<vkr::Application *>(appstate);
  if (app == nullptr) {
    return SDL_APP_FAILURE;
  }
  if (event == nullptr) {
    return SDL_APP_CONTINUE;
  }
  return ToSdlResult(app->HandleEvent(*event));
}

auto SDL_AppIterate(void *appstate) -> SDL_AppResult {
  auto *app = static_cast<vkr::Application *>(appstate);
  if (app == nullptr) {
    return SDL_APP_FAILURE;
  }
  return ToSdlResult(app->Iterate());
}

void SDL_AppQuit(void *appstate, SDL_AppResult result) {
  auto *app = static_cast<vkr::Application *>(appstate);
  if (app == nullptr) {
    return;
  }
  app->Shutdown(result == SDL_APP_SUCCESS);
  delete app;
}
