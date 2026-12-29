#pragma once

#include <memory>

union SDL_Event;

namespace vkr::platform {

enum class AppResult {
  kContinue,
  kSuccess,
  kFailure,
};

// Application lifecycle called from the platform SDL entry point. Executables
// only provide a CreateApp() factory and implement this interface; SDL's
// main-callback boilerplate lives in SdlEntry.cpp.
class App {
 public:
  virtual ~App() = default;
  App(const App &) = delete;
  auto operator=(const App &) -> App & = delete;

  virtual auto Init() -> AppResult = 0;
  virtual auto Event(const SDL_Event &event) -> AppResult = 0;
  virtual auto Iterate() -> AppResult = 0;
  virtual void Shutdown(bool success) = 0;

 protected:
  App() = default;
};

// Defined once by the application executable linking the engine entry point.
auto CreateApp(int argc, char **argv) -> std::unique_ptr<App>;

}  // namespace vkr::platform
