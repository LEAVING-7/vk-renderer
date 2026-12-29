#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

union SDL_Event;

namespace vkr {

// Engine-level gameplay actions mapped from physical keys in one place so game
// code never reads raw key codes. The viewer reuses the same action state for
// its orbit/FPS camera.
enum class Action : std::size_t {
  kMoveForward,
  kMoveBack,
  kMoveLeft,
  kMoveRight,
  kMoveDown,
  kMoveUp,
  kFast,
  kToggleCamera,
  kToggleUi,
  kCount,
};

inline constexpr std::size_t kActionCount = static_cast<std::size_t>(Action::kCount);

enum class InputResult {
  kContinue,
  kQuit,
};

// Pointer state for the editor/viewer camera (not part of game actions).
struct PointerState {
  float delta_x = 0.0F;
  float delta_y = 0.0F;
  float wheel = 0.0F;
  bool orbit_drag = false;
  bool pan_drag = false;
};

class InputState final {
 public:
  void ClearAll();
  void ClearTransient();  // edges + pointer deltas (called after a step/frame)
  void SetDown(Action action, bool down);
  void SetPressed(Action action);
  void SetReleased(Action action);

  [[nodiscard]]
  auto Down(Action action) const -> bool {
    return down_[static_cast<std::size_t>(action)];
  }
  [[nodiscard]]
  auto Pressed(Action action) const -> bool {
    return pressed_[static_cast<std::size_t>(action)];
  }
  [[nodiscard]]
  auto Released(Action action) const -> bool {
    return released_[static_cast<std::size_t>(action)];
  }

  // Fixed-step consumption: edges are only visible to one fixed step.
  void ConsumeForStep();

 private:
  std::array<bool, kActionCount> down_{};
  std::array<bool, kActionCount> pressed_{};
  std::array<bool, kActionCount> released_{};
};

// Translates SDL window events into actions/pointer state. The caller forwards
// events to the UI first and passes want_capture_mouse/keyboard so UI focus
// suppresses game/camera input. Does not depend on the editor.
class InputRouter final {
 public:
  auto HandleEvent(const SDL_Event &event, bool want_capture_mouse, bool want_capture_keyboard)
      -> InputResult;

  void Clear();

  [[nodiscard]]
  auto State() -> InputState & {
    return state_;
  }
  [[nodiscard]]
  auto State() const -> const InputState & {
    return state_;
  }
  [[nodiscard]]
  auto Pointer() -> PointerState & {
    return pointer_;
  }
  [[nodiscard]]
  auto Pointer() const -> const PointerState & {
    return pointer_;
  }
  [[nodiscard]]
  auto Orbiting() const -> bool {
    return pointer_.orbit_drag || pointer_.pan_drag;
  }

 private:
  InputState state_;
  PointerState pointer_;
};

}  // namespace vkr
