#pragma once

#include <cstdint>

#include "asset/AssetId.hpp"
#include "asset/AssetRegistry.hpp"
#include "world/World.hpp"

namespace vkr {

// Playback state for glTF node animations (owned by the runtime, edited by
// the Animation window). The AnimationSystem samples the selected animation
// for every prefab instance of `active_asset` and writes local transforms into
// the ECS world, marking dirty subtrees for TransformSystem.
struct AnimationState {
  bool playing = false;
  bool loop = true;
  float time = 0.0F;
  float speed = 1.0F;
  std::int32_t current = -1;  // index into the active asset's animations
};

class AnimationSystem final {
 public:
  // Selects the first loaded prefab asset that has animations and resets
  // playback. `start_time` >= 0 overrides the initial time.
  void Load(const World &world, const AssetRegistry &assets, float start_time);

  // Switches the asset driven by playback (used by multi-model scenes).
  void SelectAsset(AssetId asset);

  // Advances time when playing, then samples the selected animation into all
  // matching prefab instances.
  void Update(double delta_seconds, World &world, const AssetRegistry &assets);

  [[nodiscard]]
  auto State() -> AnimationState & {
    return state_;
  }

  [[nodiscard]]
  auto State() const -> const AnimationState & {
    return state_;
  }

  [[nodiscard]]
  auto ActiveAsset() const -> AssetId {
    return active_asset_;
  }

 private:
  AnimationState state_;
  AssetId active_asset_{};
  AssetId sampled_asset_{};
  std::int32_t sampled_current_ = -2;
  float sampled_time_ = 0.0F;
  bool force_sample_ = false;
};

}  // namespace vkr
