#define SDL_MAIN_USE_CALLBACKS 1

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "core/Log.hpp"
#include "input/Input.hpp"
#include "render/RenderTypes.hpp"
#include "runtime/CameraController.hpp"
#include "runtime/Engine.hpp"
#include "world/Components.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace {

struct SampleGame {
  vkr::Engine engine;
  vkr::CameraController camera;
  vkr::InputRouter input;
  entt::entity prefab_root = entt::null;
  entt::entity camera_entity = entt::null;
  std::uint64_t last_ticks_ns = 0;
  double elapsed = 0.0;
  int max_frames = 0;
  int frames = 0;
};

auto ToSdl(vkr::Renderer::Result result) -> SDL_AppResult {
  switch (result) {
    case vkr::Renderer::Result::kPresented:
    case vkr::Renderer::Result::kSkipped:
      return SDL_APP_CONTINUE;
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
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    vkr::log::Error("SDL_Init(SDL_INIT_VIDEO) failed: {}", SDL_GetError());
    return SDL_APP_FAILURE;
  }
  auto game = std::make_unique<SampleGame>();
  vkr::EngineConfig config{};
  config.window_title = "vk-renderer sample game";
  config.width = 1280;
  config.height = 720;
  if (!game->engine.Init(config)) {
    return SDL_APP_FAILURE;
  }
  std::string model_path;
#ifdef VKR_DEFAULT_MODEL_PATH
  model_path = VKR_DEFAULT_MODEL_PATH;
#endif
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i] != nullptr ? argv[i] : "";
    if (arg == "--frames" && i + 1 < argc) {
      game->max_frames = std::atoi(argv[++i]);
    } else if (arg == "--model" && i + 1 < argc) {
      model_path = argv[++i];
    } else if (!arg.empty() && arg[0] != '-') {
      model_path = arg;
    }
  }
  const vkr::AssetId asset = game->engine.LoadModel(model_path);
  if (game->engine.Assets().State(asset) != vkr::AssetState::kReady
      || game->engine.SpawnPrefab(asset) == entt::null) {
    vkr::log::Error("sample: failed to load model '{}'", model_path);
    return SDL_APP_FAILURE;
  }
  vkr::World &world = game->engine.World();
  const entt::entity light = world.CreateEntity("Sun");
  world.Registry().emplace<vkr::DirectionalLight>(light);
  game->camera_entity = world.CreateEntity("Camera");
  world.Registry().emplace<vkr::CameraComponent>(game->camera_entity);
  game->camera.InitFromWorld(world, game->engine.Assets(), game->camera_entity);
  game->camera.SetMode(vkr::CameraMode::kOrbit);
  game->camera.State().distance = std::max(game->camera.State().distance, 4.0F);
  if (const vkr::ModelData *model = game->engine.Assets().Model(asset);
      model != nullptr && !model->animations.empty()) {
    game->engine.Animation().State().playing = true;
  }
  for (const entt::entity root : world.Registry().view<vkr::PrefabRoot>()) {
    game->prefab_root = root;
    break;
  }
  // Fixed-step gameplay system: spin the prefab slowly (simulation clock).
  game->engine.AddFixedUpdate([](vkr::World &world, float step) {
    for (const entt::entity root : world.Registry().view<vkr::PrefabRoot>()) {
      vkr::LocalTransform &local = world.Registry().get<vkr::LocalTransform>(root);
      const glm::quat delta = glm::angleAxis(step * 0.4F, glm::vec3(0.0F, 1.0F, 0.0F));
      local.rotation = glm::normalize(delta * local.rotation);
      world.MarkTransformDirty(root);
    }
  });
  game->engine.SyncScene();
  *appstate = game.release();
  return SDL_APP_CONTINUE;
}

auto SDL_AppEvent(void *appstate, SDL_Event *event) -> SDL_AppResult {
  auto *game = static_cast<SampleGame *>(appstate);
  if (game == nullptr) {
    return SDL_APP_FAILURE;
  }
  if (event == nullptr) {
    return SDL_APP_CONTINUE;
  }
  if (game->input.HandleEvent(*event, false, false) == vkr::InputResult::kQuit) {
    return SDL_APP_SUCCESS;
  }
  return SDL_APP_CONTINUE;
}

auto SDL_AppIterate(void *appstate) -> SDL_AppResult {
  auto *game = static_cast<SampleGame *>(appstate);
  if (game == nullptr) {
    return SDL_APP_FAILURE;
  }
  const std::uint64_t now_ns = SDL_GetTicksNS();
  const double dt =
      game->last_ticks_ns == 0 ? 0.0 : std::min((now_ns - game->last_ticks_ns) / 1e9, 0.1);
  game->last_ticks_ns = now_ns;
  game->elapsed += dt;

  game->engine.BeginFrame(dt);
  vkr::World &world = game->engine.World();
  vkr::InputState &state = game->input.State();
  game->camera.SetMoveKey(vkr::MoveKey::kForward, state.Down(vkr::Action::kMoveForward));
  game->camera.SetMoveKey(vkr::MoveKey::kBack, state.Down(vkr::Action::kMoveBack));
  game->camera.SetMoveKey(vkr::MoveKey::kLeft, state.Down(vkr::Action::kMoveLeft));
  game->camera.SetMoveKey(vkr::MoveKey::kRight, state.Down(vkr::Action::kMoveRight));
  game->camera.SetMoveKey(vkr::MoveKey::kUp, state.Down(vkr::Action::kMoveUp));
  game->camera.SetMoveKey(vkr::MoveKey::kDown, state.Down(vkr::Action::kMoveDown));
  game->camera.SetMoveKey(vkr::MoveKey::kFast, state.Down(vkr::Action::kFast));
  if (state.Pressed(vkr::Action::kToggleCamera)) {
    game->camera.SetMode(game->camera.Mode() == vkr::CameraMode::kOrbit
                             ? vkr::CameraMode::kFps
                             : vkr::CameraMode::kOrbit);
  }
  const vkr::PointerState pointer = game->input.Pointer();
  if (game->camera.Mode() == vkr::CameraMode::kOrbit) {
    if (pointer.orbit_drag) {
      game->camera.Orbit(pointer.delta_x, pointer.delta_y);
    }
    if (pointer.pan_drag) {
      game->camera.Pan(pointer.delta_x, pointer.delta_y);
    }
  } else if (pointer.orbit_drag || pointer.pan_drag) {
    game->camera.Look(pointer.delta_x, pointer.delta_y);
  }
  if (pointer.wheel != 0.0F) {
    game->camera.Zoom(pointer.wheel);
  }
  state.ConsumeForStep();
  game->input.Pointer().delta_x = 0.0F;
  game->input.Pointer().delta_y = 0.0F;
  game->input.Pointer().wheel = 0.0F;
  game->camera.UpdateFpsMovement(dt);
  game->camera.SyncToWorld(world, game->camera_entity);
  game->engine.SyncScene();

  const VkExtent2D extent = game->engine.Extent();
  if (extent.width == 0 || extent.height == 0) {
    SDL_Delay(10);
    return SDL_APP_CONTINUE;
  }
  const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
  const vkr::RenderView view = vkr::BuildRenderView(world, game->camera_entity, aspect);
  const vkr::Renderer::Result result = game->engine.Render(view, nullptr, {});
  if (result == vkr::Renderer::Result::kFailure) {
    return SDL_APP_FAILURE;
  }
  ++game->frames;
  if (game->max_frames > 0 && game->frames >= game->max_frames) {
    return SDL_APP_SUCCESS;
  }
  return ToSdl(result);
}

void SDL_AppQuit(void *appstate, SDL_AppResult /*result*/) {
  auto *game = static_cast<SampleGame *>(appstate);
  if (game == nullptr) {
    return;
  }
  game->engine.Shutdown();
  delete game;
}
