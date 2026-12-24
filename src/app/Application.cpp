#include "app/Application.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

#include "asset/GltfLoader.hpp"
#include "core/Log.hpp"
#include "core/MathUtil.hpp"

#include <SDL3/SDL.h>

namespace vkr {

Application::Application(Options options) : options_(std::move(options)) {}

Application::~Application() { Shutdown(false); }

auto Application::Init() -> Result {
  if (!window_.Init("vk-renderer", 1280, 720)) {
    return Result::kFailure;
  }
  if (!context_.Init(window_, options_.screenshot)) {
    return Result::kFailure;
  }

  auto model = LoadModelData(options_.model_path);
  if (model == nullptr) {
    return Result::kFailure;
  }
  model_ = std::shared_ptr<const ModelData>(std::move(model));
  scene_ = std::make_unique<Scene>();
  scene_->Instantiate(model_);

  render_scene_ = std::make_shared<RenderScene>();
  if (!render_scene_->Upload(context_.Device(), context_.Allocator(), context_.Uploader(),
                             context_.Bindless(), context_.Materials(), *model_)) {
    vkr::log::Error("scene upload failed for '{}'", options_.model_path);
    render_scene_->Shutdown(context_.Bindless(), context_.Materials());
    render_scene_.reset();
    return Result::kFailure;
  }

  ui_.SetVisible(options_.show_ui);
  settings_.debug_mode = std::clamp(options_.debug_view, 0, 5);
  settings_.auto_rotate = options_.auto_rotate;
  settings_.shadow_enabled = options_.shadow_enabled;
  settings_.capture_screenshot = options_.capture_screenshot;

  const VkExtent2D initial_extent = window_.PixelExtent();
  renderer_ = std::make_unique<Renderer>(context_);
  if (!renderer_->Init(*scene_, *render_scene_, initial_extent, true)) {
    return Result::kFailure;
  }
  if (!ui_.Init(window_.Handle(), context_.Device(), renderer_->ColorFormat(),
                renderer_->ColorImageCount())) {
    return Result::kFailure;
  }
  camera_.InitFromScene(*scene_);
  if (options_.start_fps) {
    camera_.SetMode(CameraMode::kFps);
  }
  animation_.Load(*scene_, options_.animation_time.value_or(-1.0F));
  // Warm-up UI frame: auto-sizing windows need one layout pass before they
  // emit draw data, so this makes the first rendered frame (and --capture)
  // show the complete debug overlay.
  if (ui_.Initialized()) {
    const FrameStats stats{};
    const PassTimings timings{};
    UiContext warm_context{.scene = scene_.get(),
                           .camera = &camera_.State(),
                           .lighting = &lighting_,
                           .settings = &settings_,
                           .animation = &animation_.State(),
                           .stats = &stats,
                           .pass_timings = &timings,
                           .wireframe_available = renderer_->WireframeAvailable()};
    ui_.BeginFrame();
    ui_.Build(warm_context);
    ui_.EndFrame();
  }
  initialized_ = true;
  return Result::kContinue;
}

auto Application::Iterate() -> Result {
  if (!initialized_ || renderer_ == nullptr) {
    return Result::kFailure;
  }
  const std::uint64_t now_ns = SDL_GetTicksNS();
  const double delta_seconds =
      last_ticks_ns_ == 0 ? 0.0 : std::min((now_ns - last_ticks_ns_) / 1e9, 0.1);
  last_ticks_ns_ = now_ns;
  elapsed_seconds_ += delta_seconds;

  camera_.UpdateFpsMovement(delta_seconds);
  animation_.Update(delta_seconds, *scene_);
  if (settings_.auto_rotate && camera_.Mode() == CameraMode::kOrbit && !input_.Orbiting()) {
    camera_.RotateAzimuth(settings_.rotate_speed * kPi / 180.0F
                          * static_cast<float>(delta_seconds));
  }

  const VkExtent2D extent = window_.PixelExtent();
  if (extent.width == 0 || extent.height == 0) {
    SDL_Delay(10);
    return Result::kContinue;
  }
  const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);

  const FrameStats stats = renderer_->StatsNow();
  const PassTimings timings = renderer_->PassTimingsNow();
  if (ui_.Visible() && ui_.Initialized()) {
    ui_.PollDisplayScale(window_.Handle());
    ui_.BeginFrame();
    UiContext ui_context{
        .scene = scene_.get(),
        .camera = &camera_.State(),
        .lighting = &lighting_,
        .settings = &settings_,
        .animation = &animation_.State(),
        .stats = &stats,
        .pass_timings = &timings,
        .wireframe_available = renderer_->WireframeAvailable(),
        .on_reset_view = [this]() { camera_.ResetView(); },
        .on_frame_model = [this, aspect]() { camera_.FrameModel(*scene_, aspect); },
        .on_set_camera_mode = [this](CameraMode mode) { camera_.SetMode(mode); }};
    ui_.Build(ui_context);
    ui_.EndFrame();
  }
  scene_->UpdateWorldMatrices();

  FrameInput input{};
  input.extent = extent;
  input.view = camera_.ViewMatrix();
  input.projection = camera_.ProjectionMatrix(aspect);
  input.eye = camera_.EyePosition();
  input.near_plane = camera_.State().znear;
  input.far_plane = camera_.State().zfar;
  input.time_seconds = elapsed_seconds_;
  input.lighting = &lighting_;
  input.settings = &settings_;
  input.selected_node = ui_.SelectedNode();
  input.ui_draw_data = ui_.Visible() && ui_.Initialized() ? DebugUi::DrawData() : nullptr;

  const Renderer::Result result = renderer_->Render(input);
  if (result == Renderer::Result::kFailure) {
    return Result::kFailure;
  }
  if (options_.max_frames > 0
      && renderer_->FramesPresented() >= static_cast<std::uint64_t>(options_.max_frames)) {
    return Result::kSuccess;
  }
  return Result::kContinue;
}

auto Application::HandleEvent(const SDL_Event &event) -> Result {
  if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {
    const std::string path(event.drop.data);
    if (!ReloadScene(path)) {
      vkr::log::Error("keeping the current scene ('{}' failed to load)", path);
    }
    return Result::kContinue;
  }
  if (input_.HandleEvent(event, ui_, camera_) == InputResult::kQuit) {
    return Result::kSuccess;
  }
  return Result::kContinue;
}

auto Application::ReloadScene(const std::string &path) -> bool {
  // Parse CPU data first so a bad file leaves the current scene untouched.
  auto loaded = LoadModelData(path);
  if (loaded == nullptr) {
    return false;
  }
  std::shared_ptr<const ModelData> new_model(std::move(loaded));
  auto new_scene = std::make_unique<Scene>();
  new_scene->Instantiate(new_model);

  auto new_render_scene = std::make_shared<RenderScene>();
  if (!new_render_scene->Upload(context_.Device(), context_.Allocator(), context_.Uploader(),
                                context_.Bindless(), context_.Materials(), *new_model)) {
    vkr::log::Error("scene upload failed for '{}'", path);
    new_render_scene->Shutdown(context_.Bindless(), context_.Materials());
    return false;
  }
  if (!renderer_->SetScene(*new_scene, *new_render_scene)) {
    new_render_scene->Shutdown(context_.Bindless(), context_.Materials());
    return false;
  }

  // Keep the old asset/GPU scene alive until every submission that may still
  // reference it has completed; no vkDeviceWaitIdle is needed on the hot path.
  const std::uint64_t retire_value = renderer_->LastSubmittedValue();
  auto old_render_scene = std::move(render_scene_);
  auto old_model = std::move(model_);
  scene_ = std::move(new_scene);
  render_scene_ = std::move(new_render_scene);
  model_ = std::move(new_model);
  if (old_render_scene) {
    BindlessResources *bindless = &context_.Bindless();
    MaterialTable *materials = &context_.Materials();
    context_.Deletion().Defer(retire_value, [old_render_scene, old_model, bindless, materials]() {
      old_render_scene->Shutdown(*bindless, *materials);
    });
  }
  ui_.ClearSelection();
  camera_.InitFromScene(*scene_);
  animation_.Load(*scene_, -1.0F);
  options_.model_path = path;
  return true;
}

void Application::Shutdown(bool success) {
  if (success && initialized_ && renderer_ != nullptr) {
    std::printf("presented %llu frames\n",
                static_cast<unsigned long long>(renderer_->FramesPresented()));
  }
  if (renderer_ != nullptr) {
    renderer_->Shutdown();
    renderer_.reset();
  }
  if (context_) {
    ui_.Shutdown(context_.Device());
  }
  if (render_scene_ != nullptr) {
    if (context_) {
      render_scene_->Shutdown(context_.Bindless(), context_.Materials());
    }
    render_scene_.reset();
  }
  scene_.reset();
  model_.reset();
  context_.Shutdown();
  window_.Shutdown();
  initialized_ = false;
}

}  // namespace vkr
