#include "input/Input.hpp"

#include <SDL3/SDL.h>

namespace vkr {

void InputState::ClearAll() {
  down_.fill(false);
  pressed_.fill(false);
  released_.fill(false);
}

void InputState::ClearTransient() {
  pressed_.fill(false);
  released_.fill(false);
}

void InputState::SetDown(Action action, bool down) {
  const auto index = static_cast<std::size_t>(action);
  if (down && !down_[index]) {
    pressed_[index] = true;
  } else if (!down && down_[index]) {
    released_[index] = true;
  }
  down_[index] = down;
}

void InputState::SetPressed(Action action) {
  pressed_[static_cast<std::size_t>(action)] = true;
}

void InputState::SetReleased(Action action) {
  released_[static_cast<std::size_t>(action)] = true;
}

void InputState::ConsumeForStep() { ClearTransient(); }

void InputRouter::Clear() {
  state_.ClearAll();
  pointer_ = PointerState{};
}

auto InputRouter::HandleEvent(const SDL_Event &event, bool want_capture_mouse,
                              bool want_capture_keyboard) -> InputResult {
  const auto map_scancode = [](SDL_Scancode scancode) -> Action {
    switch (scancode) {
      case SDL_SCANCODE_W:
        return Action::kMoveForward;
      case SDL_SCANCODE_S:
        return Action::kMoveBack;
      case SDL_SCANCODE_A:
        return Action::kMoveLeft;
      case SDL_SCANCODE_D:
        return Action::kMoveRight;
      case SDL_SCANCODE_Q:
        return Action::kMoveDown;
      case SDL_SCANCODE_E:
        return Action::kMoveUp;
      case SDL_SCANCODE_LSHIFT:
      case SDL_SCANCODE_RSHIFT:
        return Action::kFast;
      case SDL_SCANCODE_C:
        return Action::kToggleCamera;
      case SDL_SCANCODE_F1:
        return Action::kToggleUi;
      default:
        return Action::kCount;
    }
  };
  switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      return InputResult::kQuit;
    case SDL_EVENT_KEY_DOWN: {
      if (event.key.key == SDLK_ESCAPE) {
        return InputResult::kQuit;
      }
      const Action action = map_scancode(event.key.scancode);
      if (action != Action::kCount) {
        if (action == Action::kToggleUi) {
          if (!event.key.repeat) {
            state_.SetPressed(action);
          }
        } else if (!want_capture_keyboard) {
          if (event.key.repeat) {
            if (action == Action::kMoveForward || action == Action::kMoveBack
                || action == Action::kMoveLeft || action == Action::kMoveRight
                || action == Action::kMoveDown || action == Action::kMoveUp
                || action == Action::kFast) {
              state_.SetDown(action, true);
            }
          } else {
            state_.SetDown(action, true);
          }
        }
      }
      break;
    }
    case SDL_EVENT_KEY_UP: {
      const Action action = map_scancode(event.key.scancode);
      if (action != Action::kCount && action != Action::kToggleUi
          && action != Action::kToggleCamera) {
        state_.SetDown(action, false);
      }
      break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      state_.ClearAll();
      pointer_.orbit_drag = false;
      pointer_.pan_drag = false;
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      if (!want_capture_mouse) {
        if (event.button.button == SDL_BUTTON_LEFT) {
          pointer_.orbit_drag = true;
        } else if (event.button.button == SDL_BUTTON_RIGHT) {
          pointer_.pan_drag = true;
        }
      }
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (event.button.button == SDL_BUTTON_LEFT) {
        pointer_.orbit_drag = false;
      } else if (event.button.button == SDL_BUTTON_RIGHT) {
        pointer_.pan_drag = false;
      }
      break;
    case SDL_EVENT_MOUSE_MOTION:
      if (!want_capture_mouse) {
        pointer_.delta_x += event.motion.xrel;
        pointer_.delta_y += event.motion.yrel;
      }
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      if (!want_capture_mouse) {
        pointer_.wheel += event.wheel.y;
      }
      break;
    default:
      break;
  }
  return InputResult::kContinue;
}

}  // namespace vkr
