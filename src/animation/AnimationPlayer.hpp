#pragma once

#include "core/AppState.hpp"
#include "scene/GltfLoader.hpp"

namespace vkr {

// Owns the glTF animation playback state edited by the Animation window and
// applies the selected animation's pose to the scene nodes once per frame.
class AnimationPlayer final {
 public:
  // Resets playback for a freshly loaded scene: selects the first animation
  // and applies `start_time` when it is >= 0.
  void Load(const GltfScene &scene, float start_time);

  // Advances time by `delta_seconds` when playing, then samples the selected
  // animation into the scene's local TRS.
  void Update(double delta_seconds, GltfScene &scene);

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
