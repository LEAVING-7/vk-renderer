#pragma once

#include "core/AppState.hpp"
#include "scene/Scene.hpp"

namespace vkr {

// Owns glTF animation playback state and writes sampled poses into Scene
// local transforms (marking the touched subtrees dirty for world caching).
class AnimationPlayer final {
 public:
  // Resets playback for a freshly loaded scene: selects the first animation
  // and applies `start_time` when it is >= 0.
  void Load(const Scene &scene, float start_time);

  // Advances time when playing, then samples the selected animation into the
  // scene's local transforms.
  void Update(double delta_seconds, Scene &scene);

  [[nodiscard]]
  auto State() -> AnimationState & {
    return state_;
  }

  [[nodiscard]]
  auto State() const -> const AnimationState & {
    return state_;
  }

 private:
  AnimationState state_;
};

}  // namespace vkr
