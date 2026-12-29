#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "animation/AnimationSystem.hpp"
#include "asset/AssetRegistry.hpp"
#include "gpu/GpuContext.hpp"
#include "platform/Window.hpp"
#include "render/Overlay.hpp"
#include "render/RenderTypes.hpp"
#include "render/RenderWorld.hpp"
#include "render/Renderer.hpp"
#include "runtime/CameraController.hpp"
#include "world/RenderSync.hpp"
#include "world/TransformSystem.hpp"
#include "world/World.hpp"

#include <entt/entt.hpp>

namespace vkr {

struct EngineConfig {
  std::string window_title = "vk-renderer";
  int width = 1280;
  int height = 720;
  bool vsync = true;
  ScreenshotConfig screenshot{};
};

// Runtime composition root: owns platform window, GPU context, asset registry,
// EnTT world, RenderWorld, renderer, animation system, transform system and
// render sync. Runs the documented fixed-step simulation / variable-rate render
// split; games and the viewer build their frame logic on top of it.
class Engine final {
 public:
  Engine();
  Engine(const Engine &) = delete;
  auto operator=(const Engine &) -> Engine & = delete;
  ~Engine();

  auto Init(const EngineConfig &config) -> bool;
  void Shutdown();

  // --- Simulation / frame driving -----------------------------------------
  // Polls asset worker results, runs fixed-step callbacks for the elapsed
  // time, advances animation time and accumulator (render interpolation).
  void BeginFrame(double frame_dt);

  // Propagates dirty transform subtrees, then pushes world state into the
  // render world (RenderSync).
  void SyncScene();

  auto Render(const RenderView &view, RenderOverlay *overlay = nullptr,
              std::span<const InstanceHandle> outlines = {}) -> Renderer::Result;

  void SetFixedStep(float seconds);
  [[nodiscard]]
  auto FixedStep() const -> float {
    return fixed_step_;
  }
  [[nodiscard]]
  auto AccumulatorAlpha() const -> float {
    return fixed_step_ > 0.0F ? accumulator_ / fixed_step_ : 0.0F;
  }
  [[nodiscard]]
  auto TimeSeconds() const -> double {
    return time_seconds_;
  }
  void AddFixedUpdate(std::function<void(World &, float)> callback);

  // --- Assets / world -----------------------------------------------------
  auto LoadModel(const std::string &path) -> AssetId;
  auto RequestLoadModel(const std::string &path) -> AssetId;
  auto SpawnPrefab(AssetId asset, const LocalTransform &root_transform = {}) -> entt::entity;
  auto UnloadModel(AssetId asset) -> bool;

  // --- Accessors ----------------------------------------------------------
  [[nodiscard]]
  auto Window() -> vkr::Window & {
    return window_;
  }
  [[nodiscard]]
  auto Context() -> GpuContext & {
    return context_;
  }
  [[nodiscard]]
  auto Assets() -> AssetRegistry & {
    return assets_;
  }
  [[nodiscard]]
  auto World() -> vkr::World & {
    return world_;
  }
  [[nodiscard]]
  auto RenderWorldRef() -> vkr::RenderWorld & {
    return render_world_;
  }
  [[nodiscard]]
  auto RendererRef() -> vkr::Renderer & {
    return *renderer_;
  }
  [[nodiscard]]
  auto Animation() -> AnimationSystem & {
    return animations_;
  }
  [[nodiscard]]
  auto Sync() -> RenderSync & {
    return render_sync_;
  }
  [[nodiscard]]
  auto Settings() -> RenderSettings & {
    return settings_;
  }
  [[nodiscard]]
  auto Settings() const -> const RenderSettings & {
    return settings_;
  }
  [[nodiscard]]
  auto Extent() const -> VkExtent2D {
    return window_.PixelExtent();
  }
  [[nodiscard]]
  auto StatsNow() const -> FrameStats {
    return renderer_->StatsNow();
  }
  [[nodiscard]]
  auto PassTimingsNow() const -> const PassTimings & {
    return renderer_->PassTimingsNow();
  }

 private:
  EngineConfig config_;
  vkr::Window window_;
  GpuContext context_;
  AssetRegistry assets_;
  vkr::World world_;
  vkr::RenderWorld render_world_;
  std::unique_ptr<Renderer> renderer_;
  AnimationSystem animations_;
  TransformSystem transforms_;
  RenderSync render_sync_;
  RenderSettings settings_;

  std::vector<std::function<void(vkr::World &, float)>> fixed_updates_;
  float fixed_step_ = 1.0F / 60.0F;
  double accumulator_ = 0.0;
  double time_seconds_ = 0.0;
  bool initialized_ = false;
};

}  // namespace vkr
