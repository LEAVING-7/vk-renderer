#pragma once

#include "scene/CameraController.hpp"
#include "ui/DebugUi.hpp"

union SDL_Event;

namespace vkr {

enum class InputResult { kContinue, kQuit };

// Translates SDL window events into camera/UI actions. Application owns the
// camera and UI; Renderer never sees input events.
class InputRouter final {
 public:
  auto HandleEvent(const SDL_Event &event, DebugUi &ui, CameraController &camera) -> InputResult;
  void Reset();

  [[nodiscard]]
  auto Orbiting() const -> bool {
    return mouse_orbiting_ || mouse_panning_;
  }

 private:
  bool mouse_orbiting_ = false;
  bool mouse_panning_ = false;
};

}  // namespace vkr
