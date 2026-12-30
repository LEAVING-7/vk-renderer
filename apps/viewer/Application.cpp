#include "Application.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

#include "core/Log.hpp"
#include "core/MathUtil.hpp"
#include "world/Serialization.hpp"

#include <SDL3/SDL.h>

namespace vkr {

Application::Application(Options options) : options_(std::move(options)) {}

Application::~Application() { Shutdown(false); }

auto Application::EnsureCameraEntity() -> void {
  World &world = engine_.World();
  if (world.Registry().valid(camera_entity_)) {
    return;
  }
  camera_entity_ = world.FindActiveCamera();
  if (camera_entity_ == entt::null) {
    camera_entity_ = world.CreateEntity("Camera");
    world.Registry().emplace<CameraComponent>(camera_entity_);
  }
}

auto Application::MakeUiContext() -> UiContext {
  World &world = engine_.World();
  const FrameStats stats = engine_.StatsNow();
  const PassTimings timings = engine_.PassTimingsNow();
  const float aspect =
      engine_.Extent().height > 0
          ? static_cast<float>(engine_.Extent().width) / static_cast<float>(engine_.Extent().height)
          : 1.0F;
  UiContext context{};
  context.world = &world;
  context.assets = &engine_.Assets();
  context.animation = &engine_.Animation();
  context.camera = &camera_.State();
  context.settings = &engine_.Settings();
  context.stats = &stats;
  context.pass_timings = &timings;
  context.wireframe_available = engine_.RendererRef().WireframeAvailable();
  context.on_reset_view = [this]() { camera_.ResetView(); };
  context.on_frame_model = [this, aspect]() {
    camera_.FrameModel(engine_.World(), engine_.Assets(), aspect);
  };
  context.on_set_camera_mode = [this](CameraMode mode) { camera_.SetMode(mode); };
  context.on_unload_asset = [this](AssetId asset) {
    if (engine_.UnloadModel(asset)) {
      EnsureCameraEntity();
    } else {
      vkr::log::Error("failed to unload asset");
    }
  };
  return context;
}

auto Application::Init() -> platform::AppResult {
  EngineConfig config{};
  config.window_title = "vk-renderer";
  config.width = 1280;
  config.height = 720;
  config.screenshot = options_.screenshot;
  if (!engine_.Init(config)) {
    return platform::AppResult::kFailure;
  }
  World &world = engine_.World();
  RenderSettings &settings = engine_.Settings();
  settings.debug.debug_mode = std::clamp(options_.debug_view, 0, 6);
  settings.auto_rotate = options_.auto_rotate;
  settings.quality.shadow_enabled = options_.shadow_enabled;
  settings.quality.occlusion_culling = options_.occlusion_culling;
  settings.quality.taa_enabled = options_.taa_enabled;
  settings.quality.clustered_lights = options_.clustered_lights;
  settings.debug.capture_screenshot = options_.capture_screenshot;

  if (!options_.scene_path.empty()) {
    if (!LoadWorldScene(world, engine_.Assets(), options_.scene_path)) {
      vkr::log::Error("failed to load scene '{}'", options_.scene_path);
      return platform::AppResult::kFailure;
    }
  } else {
    const AssetId initial_asset = engine_.LoadModel(options_.model_path);
    if (engine_.Assets().State(initial_asset) != AssetState::kReady
        || engine_.SpawnPrefab(initial_asset) == entt::null) {
      vkr::log::Error("failed to load model '{}'", options_.model_path);
      return platform::AppResult::kFailure;
    }
  }
  if (world.Registry().view<DirectionalLight>().empty()) {
    const entt::entity light = world.CreateEntity("Sun");
    world.Registry().emplace<DirectionalLight>(light);
  }
  EnsureCameraEntity();
  if (options_.start_fps) {
    camera_.SetMode(CameraMode::kFps);
  }
  camera_.InitFromWorld(world, engine_.Assets(), camera_entity_);
  if (options_.start_fps) {
    camera_.SetMode(CameraMode::kFps);
  }
  engine_.Animation().Load(world, engine_.Assets(), options_.animation_time.value_or(-1.0F));
  for (const std::string &extra : options_.extra_models) {
    if (!AddModel(extra)) {
      vkr::log::Warning("failed to load extra model '{}'", extra);
    }
  }
  if (!options_.save_scene_path.empty()) {
    if (!SaveWorldScene(world, engine_.Assets(), options_.save_scene_path)) {
      vkr::log::Warning("failed to save scene '{}'", options_.save_scene_path);
    }
  }

  ui_.SetVisible(options_.show_ui);
  if (!ui_.Init(engine_.Window().Handle(), engine_.Context().Device(),
                engine_.RendererRef().ColorFormat(), engine_.RendererRef().ColorImageCount())) {
    return platform::AppResult::kFailure;
  }
  if (ui_.Initialized()) {
    const FrameStats stats{};
    const PassTimings timings{};
    UiContext warm{};
    warm.world = &world;
    warm.assets = &engine_.Assets();
    warm.animation = &engine_.Animation();
    warm.camera = &camera_.State();
    warm.settings = &settings;
    warm.stats = &stats;
    warm.pass_timings = &timings;
    warm.wireframe_available = engine_.RendererRef().WireframeAvailable();
    ui_.BeginFrame();
    ui_.Build(warm);
    ui_.EndFrame();
  }
  initialized_ = true;
  return platform::AppResult::kContinue;
}

auto Application::Iterate() -> platform::AppResult {
  if (!initialized_) {
    return platform::AppResult::kFailure;
  }
  const std::uint64_t now_ns = SDL_GetTicksNS();
  const double delta_seconds =
      last_ticks_ns_ == 0 ? 0.0 : std::min((now_ns - last_ticks_ns_) / 1e9, 0.1);
  last_ticks_ns_ = now_ns;

  engine_.BeginFrame(delta_seconds);
  World &world = engine_.World();
  RenderSettings &settings = engine_.Settings();

  // Apply mapped actions/pointer state to the editor camera rig.
  InputState &state = input_.State();
  const auto set_move = [&state, this](MoveKey key, Action action) {
    camera_.SetMoveKey(key, state.Down(action));
  };
  set_move(MoveKey::kForward, Action::kMoveForward);
  set_move(MoveKey::kBack, Action::kMoveBack);
  set_move(MoveKey::kLeft, Action::kMoveLeft);
  set_move(MoveKey::kRight, Action::kMoveRight);
  set_move(MoveKey::kDown, Action::kMoveDown);
  set_move(MoveKey::kUp, Action::kMoveUp);
  set_move(MoveKey::kFast, Action::kFast);
  if (state.Pressed(Action::kToggleCamera)) {
    camera_.SetMode(camera_.Mode() == CameraMode::kOrbit ? CameraMode::kFps : CameraMode::kOrbit);
  }
  if (state.Pressed(Action::kToggleUi)) {
    ui_.ToggleVisible();
  }
  const PointerState pointer = input_.Pointer();
  if (camera_.Mode() == CameraMode::kOrbit) {
    if (pointer.orbit_drag) {
      camera_.Orbit(pointer.delta_x, pointer.delta_y);
    }
    if (pointer.pan_drag) {
      camera_.Pan(pointer.delta_x, pointer.delta_y);
    }
  } else if (pointer.orbit_drag || pointer.pan_drag) {
    camera_.Look(pointer.delta_x, pointer.delta_y);
  }
  if (pointer.wheel != 0.0F) {
    camera_.Zoom(pointer.wheel);
  }
  state.ConsumeForStep();
  input_.Pointer().delta_x = 0.0F;
  input_.Pointer().delta_y = 0.0F;
  input_.Pointer().wheel = 0.0F;

  camera_.UpdateFpsMovement(delta_seconds);
  if (settings.auto_rotate && camera_.Mode() == CameraMode::kOrbit && !input_.Orbiting()) {
    camera_.RotateAzimuth(settings.rotate_speed * kPi / 180.0F * static_cast<float>(delta_seconds));
  }
  EnsureCameraEntity();
  camera_.SyncToWorld(world, camera_entity_);
  engine_.SyncScene();

  const VkExtent2D extent = engine_.Extent();
  if (extent.width == 0 || extent.height == 0) {
    SDL_Delay(10);
    return platform::AppResult::kContinue;
  }
  const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);

  if (ui_.Visible() && ui_.Initialized()) {
    ui_.PollDisplayScale(engine_.Window().Handle());
    ui_.BeginFrame();
    ui_.Build(MakeUiContext());
    ui_.EndFrame();
  }
  outlines_.clear();
  if (ui_.SelectedEntity() != entt::null && world.Registry().valid(ui_.SelectedEntity())) {
    engine_.Sync().CollectOutlines(world, ui_.SelectedEntity(), outlines_);
  }
  const RenderView view = BuildRenderView(world, camera_entity_, aspect);
  RenderOverlay *overlay = ui_.Visible() && ui_.Initialized() ? &overlay_ : nullptr;
  const Renderer::Result result = engine_.Render(view, overlay, outlines_);
  if (result == Renderer::Result::kFailure) {
    return platform::AppResult::kFailure;
  }
  if (options_.max_frames > 0
      && engine_.RendererRef().FramesPresented()
             >= static_cast<std::uint64_t>(options_.max_frames)) {
    return platform::AppResult::kSuccess;
  }
  return platform::AppResult::kContinue;
}

auto Application::Event(const SDL_Event &event) -> platform::AppResult {
  if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {
    const std::string path(event.drop.data);
    if (!AddModel(path)) {
      vkr::log::Error("keeping the current scene ('{}' failed to load)", path);
    }
    return platform::AppResult::kContinue;
  }
  if (ui_.Initialized()) {
    ui_.ProcessEvent(event);
  }
  if (input_.HandleEvent(event, ui_.WantCaptureMouse(), ui_.WantCaptureKeyboard())
      == InputResult::kQuit) {
    return platform::AppResult::kSuccess;
  }
  return platform::AppResult::kContinue;
}

auto Application::AddModel(const std::string &path) -> bool {
  const AssetId asset = engine_.LoadModel(path);
  if (engine_.Assets().State(asset) != AssetState::kReady) {
    return false;
  }
  const ModelData *model = engine_.Assets().Model(asset);
  const float spacing =
      model != nullptr ? std::max(model->fit_max[0] - model->fit_min[0], 1.0F) : 1.0F;
  std::size_t root_count = 0;
  for (const entt::entity root : engine_.World().Registry().view<PrefabRoot>()) {
    static_cast<void>(root);
    ++root_count;
  }
  LocalTransform root;
  root.translation.x = spacing * 1.2F * static_cast<float>(root_count);
  if (engine_.SpawnPrefab(asset, root) == entt::null) {
    return false;
  }
  if (engine_.Animation().ActiveAsset().Valid() == false && model != nullptr
      && !model->animations.empty()) {
    engine_.Animation().SelectAsset(asset);
  }
  if (camera_entity_ == entt::null) {
    EnsureCameraEntity();
    camera_.InitFromWorld(engine_.World(), engine_.Assets(), camera_entity_);
  }
  options_.model_path = path;
  return true;
}

void Application::Shutdown(bool success) {
  if (success && initialized_) {
    std::printf("presented %llu frames\n",
                static_cast<unsigned long long>(engine_.RendererRef().FramesPresented()));
  }
  const bool engine_alive = static_cast<bool>(engine_.Context());
  if (engine_alive) {
    // Wait for the device, then destroy ImGui before the device goes away.
    engine_.RendererRef().Shutdown();
    ui_.Shutdown(engine_.Context().Device());
  }
  engine_.Shutdown();
  initialized_ = false;
}

}  // namespace vkr
