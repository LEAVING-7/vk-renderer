#include "app/InputRouter.hpp"

#include <SDL3/SDL.h>

namespace vkr {

void InputRouter::Reset() {
  mouse_orbiting_ = false;
  mouse_panning_ = false;
}

auto InputRouter::HandleEvent(const SDL_Event &event, DebugUi &ui, CameraController &camera)
    -> InputResult {
  ui.ProcessEvent(event);
  const bool want_capture_mouse = ui.WantCaptureMouse();
  const bool want_capture_keyboard = ui.WantCaptureKeyboard();
  const auto set_move_key = [&camera](SDL_Scancode scancode, bool down) {
    MoveKey move_key;
    switch (scancode) {
      case SDL_SCANCODE_W:
        move_key = MoveKey::kForward;
        break;
      case SDL_SCANCODE_S:
        move_key = MoveKey::kBack;
        break;
      case SDL_SCANCODE_A:
        move_key = MoveKey::kLeft;
        break;
      case SDL_SCANCODE_D:
        move_key = MoveKey::kRight;
        break;
      case SDL_SCANCODE_Q:
        move_key = MoveKey::kDown;
        break;
      case SDL_SCANCODE_E:
        move_key = MoveKey::kUp;
        break;
      case SDL_SCANCODE_LSHIFT:
      case SDL_SCANCODE_RSHIFT:
        move_key = MoveKey::kFast;
        break;
      default:
        return;
    }
    camera.SetMoveKey(move_key, down);
  };
  switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      return InputResult::kQuit;
    case SDL_EVENT_KEY_DOWN:
      if (event.key.key == SDLK_ESCAPE) {
        return InputResult::kQuit;
      }
      if (event.key.key == SDLK_F1) {
        ui.ToggleVisible();
      }
      if (!event.key.repeat && !want_capture_keyboard) {
        if (event.key.scancode == SDL_SCANCODE_C) {
          camera.SetMode(camera.Mode() == CameraMode::kOrbit ? CameraMode::kFps
                                                             : CameraMode::kOrbit);
        } else {
          set_move_key(event.key.scancode, true);
        }
      }
      break;
    case SDL_EVENT_KEY_UP:
      set_move_key(event.key.scancode, false);
      break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
      camera.ClearMoveKeys();
      mouse_orbiting_ = false;
      mouse_panning_ = false;
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      if (!want_capture_mouse) {
        if (event.button.button == SDL_BUTTON_LEFT) {
          mouse_orbiting_ = true;
        } else if (event.button.button == SDL_BUTTON_RIGHT) {
          mouse_panning_ = true;
        }
      }
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (event.button.button == SDL_BUTTON_LEFT) {
        mouse_orbiting_ = false;
      } else if (event.button.button == SDL_BUTTON_RIGHT) {
        mouse_panning_ = false;
      }
      break;
    case SDL_EVENT_MOUSE_MOTION:
      if (camera.Mode() == CameraMode::kOrbit) {
        if (!want_capture_mouse && mouse_orbiting_) {
          camera.Orbit(event.motion.xrel, event.motion.yrel);
        }
        if (!want_capture_mouse && mouse_panning_) {
          camera.Pan(event.motion.xrel, event.motion.yrel);
        }
      } else if (!want_capture_mouse && (mouse_orbiting_ || mouse_panning_)) {
        camera.Look(event.motion.xrel, event.motion.yrel);
      }
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      if (!want_capture_mouse) {
        camera.Zoom(event.wheel.y);
      }
      break;
    default:
      break;
  }
  return InputResult::kContinue;
}

}  // namespace vkr
