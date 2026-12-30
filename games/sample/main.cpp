#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "core/Log.hpp"
#include "core/MathUtil.hpp"
#include "input/Input.hpp"
#include "platform/App.hpp"
#include "render/RenderTypes.hpp"
#include "runtime/CameraController.hpp"
#include "runtime/Engine.hpp"
#include "vkr_material_dissolve.h"
#include "world/Components.hpp"

#include <SDL3/SDL.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace {

auto ToAppResult(vkr::Renderer::Result result) -> vkr::platform::AppResult {
  switch (result) {
    case vkr::Renderer::Result::kPresented:
    case vkr::Renderer::Result::kSkipped:
      return vkr::platform::AppResult::kContinue;
    case vkr::Renderer::Result::kFailure:
      return vkr::platform::AppResult::kFailure;
  }
  return vkr::platform::AppResult::kFailure;
}

class SampleGame final : public vkr::platform::App {
 public:
  SampleGame(int argc, char **argv) {
#ifdef VKR_DEFAULT_MODEL_PATH
    model_path_ = VKR_DEFAULT_MODEL_PATH;
#endif
    for (int i = 1; i < argc; ++i) {
      const std::string arg = argv[i] != nullptr ? argv[i] : "";
      if (arg == "--frames" && i + 1 < argc) {
        max_frames_ = std::atoi(argv[++i]);
      } else if (arg == "--model" && i + 1 < argc) {
        model_path_ = argv[++i];
      } else if (!arg.empty() && arg[0] != '-') {
        model_path_ = arg;
      }
    }
  }

  auto Init() -> vkr::platform::AppResult override {
    vkr::EngineConfig config{};
    config.window_title = "vk-renderer sample game";
    config.width = 1280;
    config.height = 720;
    if (!engine_.Init(config)) {
      return vkr::platform::AppResult::kFailure;
    }
    const vkr::AssetId asset = engine_.LoadModel(model_path_);
    if (engine_.Assets().State(asset) != vkr::AssetState::kReady
        || engine_.SpawnPrefab(asset) == entt::null) {
      vkr::log::Error("sample: failed to load model '{}'", model_path_);
      return vkr::platform::AppResult::kFailure;
    }
    vkr::World &world = engine_.World();
    const entt::entity light = world.CreateEntity("Sun");
    world.Registry().emplace<vkr::DirectionalLight>(light);
    const entt::entity point_light = world.CreateEntity("Fill light");
    vkr::PointLight fill;
    fill.color[0] = 0.4F;
    fill.color[1] = 0.65F;
    fill.color[2] = 1.0F;
    fill.intensity = 35.0F;
    fill.range = 12.0F;
    world.Registry().emplace<vkr::PointLight>(point_light, fill);
    world.Registry().get<vkr::LocalTransform>(point_light).translation = {2.5F, 2.2F, 2.5F};
    world.MarkTransformDirty(point_light);
    const entt::entity spot_light = world.CreateEntity("Key spot");
    vkr::SpotLight key_spot;
    key_spot.color[0] = 1.0F;
    key_spot.color[1] = 0.8F;
    key_spot.color[2] = 0.55F;
    key_spot.intensity = 70.0F;
    key_spot.range = 15.0F;
    key_spot.inner_angle_deg = 14.0F;
    key_spot.outer_angle_deg = 28.0F;
    world.Registry().emplace<vkr::SpotLight>(spot_light, key_spot);
    vkr::LocalTransform spot_local;
    spot_local.translation = {-2.5F, 3.5F, 2.0F};
    spot_local.rotation = vkr::QuatLookAlong(-spot_local.translation);
    world.Registry().get<vkr::LocalTransform>(spot_light) = spot_local;
    world.MarkTransformDirty(spot_light);
    camera_entity_ = world.CreateEntity("Camera");
    world.Registry().emplace<vkr::CameraComponent>(camera_entity_);
    camera_.InitFromWorld(world, engine_.Assets(), camera_entity_);
    camera_.SetMode(vkr::CameraMode::kOrbit);
    camera_.State().distance = std::max(camera_.State().distance, 4.0F);
    if (const vkr::ModelData *model = engine_.Assets().Model(asset);
        model != nullptr && !model->animations.empty()) {
      engine_.Animation().State().playing = true;
    }
    // Game-registered custom material type (no engine code changes): a
    // procedural dissolve quad driven by InstanceData::custom in fixed step.
    vkr::MaterialTypeId dissolve_type = engine_.RenderWorldRef().MaterialTypes().Register(
        vkr::generated::MakeMaterialType_dissolve());
    if (dissolve_type != vkr::kInvalidMaterialTypeId) {
      struct DissolveParamsBlock {
        float tint[4];
        float threshold;
        float pad[3];
      };

      DissolveParamsBlock params{{1.0F, 0.45F, 0.1F, 1.0F}, 0.12F, {}};
      const vkr::MaterialHandle dissolve_material = engine_.RenderWorldRef().CreateMaterial(
          dissolve_type,
          std::span<const std::byte>(reinterpret_cast<const std::byte *>(&params), sizeof(params)));
      std::vector<vkr::Vertex> vertices(4);
      vertices[0].position[0] = -1.0F;
      vertices[0].position[1] = -1.0F;
      vertices[1].position[0] = 1.0F;
      vertices[1].position[1] = -1.0F;
      vertices[2].position[0] = 1.0F;
      vertices[2].position[1] = 1.0F;
      vertices[3].position[0] = -1.0F;
      vertices[3].position[1] = 1.0F;
      for (vkr::Vertex &v : vertices) {
        v.normal[2] = 1.0F;
      }
      const std::array<std::uint32_t, 6> indices = {0, 1, 2, 0, 2, 3};
      vkr::MeshPrimitiveDesc primitive{};
      primitive.index_count = static_cast<std::uint32_t>(indices.size());
      primitive.material = dissolve_material;
      const vkr::MeshDesc mesh_desc{
          .vertices = std::span<const vkr::Vertex>(vertices),
          .indices = std::span<const std::uint32_t>(indices),
          .primitives = std::span<const vkr::MeshPrimitiveDesc>(&primitive, 1),
      };
      const vkr::MeshHandle quad = engine_.RenderWorldRef().CreateMesh(mesh_desc);
      vkr::InstanceDesc quad_desc{};
      quad_desc.mesh = quad;
      quad_desc.transform = glm::translate(glm::mat4(1.0F), glm::vec3(2.2F, 1.6F, 0.0F));
      quad_desc.custom = glm::vec4(0.5F, 0.0F, 0.0F, 0.0F);
      const vkr::InstanceHandle quad_instance = engine_.RenderWorldRef().AddInstance(quad_desc);
      engine_.AddFixedUpdate(
          [instance = quad_instance, rw = &engine_.RenderWorldRef()](vkr::World &, float) {
            static float progress = 0.5F;
            progress = 0.5F + 0.45F * SDL_sin(static_cast<double>(SDL_GetTicks()) * 0.0012);
            rw->SetCustom(instance, glm::vec4(progress, 0.0F, 0.0F, 0.0F));
          });
    }

    // Fixed-step gameplay system: spin the prefab slowly (simulation clock).
    engine_.AddFixedUpdate([](vkr::World &world, float step) {
      for (const entt::entity root : world.Registry().view<vkr::PrefabRoot>()) {
        vkr::LocalTransform &local = world.Registry().get<vkr::LocalTransform>(root);
        const glm::quat delta = glm::angleAxis(step * 0.4F, glm::vec3(0.0F, 1.0F, 0.0F));
        local.rotation = glm::normalize(delta * local.rotation);
        world.MarkTransformDirty(root);
      }
    });
    engine_.SyncScene();
    return vkr::platform::AppResult::kContinue;
  }

  auto Event(const SDL_Event &event) -> vkr::platform::AppResult override {
    if (input_.HandleEvent(event, false, false) == vkr::InputResult::kQuit) {
      return vkr::platform::AppResult::kSuccess;
    }
    return vkr::platform::AppResult::kContinue;
  }

  auto Iterate() -> vkr::platform::AppResult override {
    const std::uint64_t now_ns = SDL_GetTicksNS();
    const double dt = last_ticks_ns_ == 0 ? 0.0 : std::min((now_ns - last_ticks_ns_) / 1e9, 0.1);
    last_ticks_ns_ = now_ns;

    engine_.BeginFrame(dt);
    vkr::World &world = engine_.World();
    vkr::InputState &state = input_.State();
    camera_.SetMoveKey(vkr::MoveKey::kForward, state.Down(vkr::Action::kMoveForward));
    camera_.SetMoveKey(vkr::MoveKey::kBack, state.Down(vkr::Action::kMoveBack));
    camera_.SetMoveKey(vkr::MoveKey::kLeft, state.Down(vkr::Action::kMoveLeft));
    camera_.SetMoveKey(vkr::MoveKey::kRight, state.Down(vkr::Action::kMoveRight));
    camera_.SetMoveKey(vkr::MoveKey::kUp, state.Down(vkr::Action::kMoveUp));
    camera_.SetMoveKey(vkr::MoveKey::kDown, state.Down(vkr::Action::kMoveDown));
    camera_.SetMoveKey(vkr::MoveKey::kFast, state.Down(vkr::Action::kFast));
    if (state.Pressed(vkr::Action::kToggleCamera)) {
      camera_.SetMode(camera_.Mode() == vkr::CameraMode::kOrbit ? vkr::CameraMode::kFps
                                                                : vkr::CameraMode::kOrbit);
    }
    const vkr::PointerState pointer = input_.Pointer();
    if (camera_.Mode() == vkr::CameraMode::kOrbit) {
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
    camera_.UpdateFpsMovement(dt);
    camera_.SyncToWorld(world, camera_entity_);
    engine_.SyncScene();

    const VkExtent2D extent = engine_.Extent();
    if (extent.width == 0 || extent.height == 0) {
      SDL_Delay(10);
      return vkr::platform::AppResult::kContinue;
    }
    const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const vkr::RenderView view = vkr::BuildRenderView(world, camera_entity_, aspect);
    const vkr::Renderer::Result result = engine_.Render(view, nullptr, {});
    if (result == vkr::Renderer::Result::kFailure) {
      return vkr::platform::AppResult::kFailure;
    }
    ++frames_;
    if (max_frames_ > 0 && frames_ >= max_frames_) {
      return vkr::platform::AppResult::kSuccess;
    }
    return ToAppResult(result);
  }

  void Shutdown(bool /*success*/) override { engine_.Shutdown(); }

 private:
  vkr::Engine engine_;
  vkr::CameraController camera_;
  vkr::InputRouter input_;
  entt::entity camera_entity_ = entt::null;
  std::uint64_t last_ticks_ns_ = 0;
  std::string model_path_;
  int max_frames_ = 0;
  int frames_ = 0;
};

auto MakeSampleGame(int argc, char **argv) -> std::unique_ptr<vkr::platform::App> {
  return std::make_unique<SampleGame>(argc, argv);
}

}  // namespace

namespace vkr::platform {

auto CreateApp(int argc, char **argv) -> std::unique_ptr<App> { return MakeSampleGame(argc, argv); }

}  // namespace vkr::platform
