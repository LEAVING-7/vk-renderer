#include "runtime/Engine.hpp"

#include <algorithm>
#include <utility>

#include "core/Log.hpp"

namespace vkr {

Engine::Engine() = default;

Engine::~Engine() { Shutdown(); }

auto Engine::Init(const EngineConfig &config) -> bool {
  Shutdown();
  config_ = config;
  if (!window_.Init(config_.window_title.c_str(), config_.width, config_.height)) {
    return false;
  }
  if (!context_.Init(window_, config_.screenshot)) {
    Shutdown();
    return false;
  }
  if (!render_world_.Init(context_)) {
    vkr::log::Error("failed to initialize render world");
    Shutdown();
    return false;
  }
  renderer_ = std::make_unique<Renderer>(context_);
  if (!renderer_->Init(render_world_, window_.PixelExtent(), config_.vsync)) {
    Shutdown();
    return false;
  }
  settings_.vsync = config_.vsync;
  initialized_ = true;
  return true;
}

void Engine::Shutdown() {
  if (renderer_ != nullptr) {
    // Waits for the device to go idle before GPU resources are released.
    renderer_->Shutdown();
    renderer_.reset();
  }
  if (context_) {
    render_sync_.Shutdown(render_world_);
  }
  world_.Clear();
  assets_.Shutdown();
  render_world_.Shutdown();
  context_.Shutdown();
  window_.Shutdown();
  fixed_updates_.clear();
  accumulator_ = 0.0;
  time_seconds_ = 0.0;
  initialized_ = false;
}

void Engine::BeginFrame(double frame_dt) {
  assets_.Poll();
  const double clamped = std::clamp(frame_dt, 0.0, 0.1);
  accumulator_ += clamped;
  while (accumulator_ >= static_cast<double>(fixed_step_)) {
    for (auto &callback : fixed_updates_) {
      callback(world_, fixed_step_);
    }
    accumulator_ -= static_cast<double>(fixed_step_);
  }
  time_seconds_ += clamped;
  animations_.Update(clamped, world_, assets_);
}

void Engine::SyncScene() {
  transforms_.Propagate(world_);
  render_sync_.Run(world_, assets_, render_world_, renderer_->LastSubmittedValue());
}

auto Engine::Render(const RenderView &view, RenderOverlay *overlay,
                    std::span<const InstanceHandle> outlines) -> Renderer::Result {
  if (!initialized_ || renderer_ == nullptr) {
    return Renderer::Result::kFailure;
  }
  const VkExtent2D extent = window_.PixelExtent();
  if (extent.width == 0 || extent.height == 0) {
    return Renderer::Result::kSkipped;
  }
  FrameInput input{};
  input.view = view;
  input.extent = extent;
  input.time_seconds = time_seconds_;
  input.settings = &settings_;
  input.overlay = overlay;
  input.outlines = outlines;
  return renderer_->Render(input);
}

void Engine::SetFixedStep(float seconds) {
  if (seconds > 0.0F) {
    fixed_step_ = seconds;
  }
}

void Engine::AddFixedUpdate(std::function<void(vkr::World &, float)> callback) {
  if (callback) {
    fixed_updates_.push_back(std::move(callback));
  }
}

auto Engine::LoadModel(const std::string &path) -> AssetId {
  return assets_.LoadModel(path);
}

auto Engine::RequestLoadModel(const std::string &path) -> AssetId {
  return assets_.RequestLoad(path);
}

auto Engine::SpawnPrefab(AssetId asset, const LocalTransform &root_transform) -> entt::entity {
  return world_.InstantiatePrefab(assets_, asset, root_transform);
}

auto Engine::UnloadModel(AssetId asset) -> bool {
  if (!asset.Valid()) {
    return false;
  }
  std::vector<entt::entity> roots;
  for (const entt::entity entity : world_.Registry().view<PrefabRoot>()) {
    if (world_.Registry().get<PrefabRoot>(entity).asset == asset) {
      roots.push_back(entity);
    }
  }
  for (const entt::entity root : roots) {
    world_.DestroyEntity(root);
  }
  if (!assets_.Unload(asset)) {
    return false;
  }
  if (animations_.ActiveAsset() == asset) {
    animations_.Load(world_, assets_, -1.0F);
  }
  render_sync_.Run(world_, assets_, render_world_, renderer_->LastSubmittedValue());
  return true;
}

}  // namespace vkr
