#pragma once

#include <optional>
#include <string>
#include <vector>

#include "gpu/Screenshot.hpp"

namespace vkr {

// Startup options resolved outside the renderer (normally from the command
// line in the viewer entry). Plain data: embedding code can construct it
// without going through argv.
struct Options {
  std::string model_path;
  std::string scene_path;
  std::string save_scene_path;
  std::vector<std::string> extra_models;
  ScreenshotConfig screenshot;
  int max_frames = 0;
  int debug_view = 0;  // 0 lit, 1 base color, 2 normals, 3 metallic, 4 roughness, 5 UV, 6 shadows
  bool show_ui = true;
  bool start_fps = false;
  bool auto_rotate = false;
  bool shadow_enabled = true;
  bool occlusion_culling = false;
  bool taa_enabled = true;
  bool clustered_lights = true;
  std::optional<float> animation_time;
  bool capture_screenshot = false;
};

// Parses argv into startup options. Logs diagnostics/usage on malformed input
// or missing model and returns nullopt; Renderer never parses argv itself.
[[nodiscard]]
auto ParseOptions(int argc, char **argv) -> std::optional<Options>;

}  // namespace vkr
