#include <memory>
#include <optional>
#include <utility>

#include "Application.hpp"
#include "Options.hpp"
#include "platform/App.hpp"

namespace vkr::platform {

auto CreateApp(int argc, char **argv) -> std::unique_ptr<App> {
  std::optional<Options> options = ParseOptions(argc, argv);
  if (!options.has_value()) {
    return nullptr;
  }
  return std::make_unique<Application>(std::move(*options));
}

}  // namespace vkr::platform
