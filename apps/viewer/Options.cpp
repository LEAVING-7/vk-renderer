#include "Options.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <string_view>
#include <system_error>

#include "core/Log.hpp"

namespace vkr {

namespace {

template <typename T>
auto ParseNumber(std::string_view text, T &out) -> bool {
  const char *begin = text.data();
  const char *end = begin + text.size();
  const auto result = std::from_chars(begin, end, out);
  return result.ec == std::errc{} && result.ptr == end;
}

void PrintUsage() {
  std::fprintf(stderr,
               "usage: vk_renderer (--model <scene.gltf|scene.glb> | --scene <file>) [options]\n"
               "  --model <path>                  glTF/GLB scene to load\n"
               "  --scene <path>                  load a .vkrscene scene file\n"
               "  --save-scene <path>             write the initialized world as a .vkrscene\n"
               "  --add-model <path>              spawn an additional model (repeatable)\n"
               "  --frames <N>                    render N frames then exit (0 = until closed)\n"
               "  --no-ui                         hide the debug UI\n"
               "  --fps                           start in FPS camera mode\n"
               "  --debug-view <0-6>              initial debug shading mode\n"
               "  --turntable                     start with orbit auto-rotation\n"
               "  --no-shadows                    disable directional shadows\n"
               "  --no-taa                        disable temporal anti-aliasing\n"
               "  --no-clustered-lights           brute-force local lights for comparison\n"
               "  --occlusion                     enable two-phase Hi-Z occlusion culling\n"
               "  --anim-time <sec>               initial animation time\n"
               "  --capture                       capture one UI screenshot on the first frame\n"
               "  --screenshot <frames>           Vulkan screenshot layer frame list\n"
               "  --screenshot-dir <dir>          Vulkan screenshot layer output directory\n"
               "  --screenshot-format <fmt>       Vulkan screenshot layer color format\n");
}

}  // namespace

auto ParseOptions(int argc, char **argv) -> std::optional<Options> {
  Options options;
  const auto fail = [](std::string_view message) -> std::optional<Options> {
    vkr::log::Error("{}", message);
    PrintUsage();
    return std::nullopt;
  };

  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i] != nullptr ? argv[i] : "";
    const auto read_value = [&]() -> const char * {
      if (i + 1 >= argc) {
        return nullptr;
      }
      return argv[++i];
    };

    if (arg == "--frames") {
      const char *value = read_value();
      if (value == nullptr || !ParseNumber(value, options.max_frames)) {
        return value == nullptr ? fail("missing value for --frames")
                                : fail("invalid value for --frames");
      }
    } else if (arg == "--model") {
      const char *value = read_value();
      if (value == nullptr) {
        return fail("missing value for --model");
      }
      options.model_path = value;
    } else if (arg == "--scene") {
      const char *value = read_value();
      if (value == nullptr) {
        return fail("missing value for --scene");
      }
      options.scene_path = value;
    } else if (arg == "--save-scene") {
      const char *value = read_value();
      if (value == nullptr) {
        return fail("missing value for --save-scene");
      }
      options.save_scene_path = value;
    } else if (arg == "--no-ui") {
      options.show_ui = false;
    } else if (arg == "--fps") {
      options.start_fps = true;
    } else if (arg == "--debug-view") {
      int value = 0;
      const char *text = read_value();
      if (text == nullptr || !ParseNumber(text, value)) {
        return text == nullptr ? fail("missing value for --debug-view")
                               : fail("invalid value for --debug-view");
      }
      options.debug_view = std::clamp(value, 0, 6);
    } else if (arg == "--turntable") {
      options.auto_rotate = true;
    } else if (arg == "--no-shadows") {
      options.shadow_enabled = false;
    } else if (arg == "--no-taa") {
      options.taa_enabled = false;
    } else if (arg == "--no-clustered-lights") {
      options.clustered_lights = false;
    } else if (arg == "--occlusion") {
      options.occlusion_culling = true;
    } else if (arg == "--add-model") {
      const char *value = read_value();
      if (value == nullptr) {
        return fail("missing value for --add-model");
      }
      options.extra_models.emplace_back(value);
    } else if (arg == "--anim-time") {
      float value = 0.0F;
      const char *text = read_value();
      if (text == nullptr || !ParseNumber(text, value)) {
        return text == nullptr ? fail("missing value for --anim-time")
                               : fail("invalid value for --anim-time");
      }
      options.animation_time = value;
    } else if (arg == "--capture") {
      options.capture_screenshot = true;
    } else if (arg == "--screenshot") {
      const char *value = read_value();
      if (value == nullptr) {
        return fail("missing value for --screenshot");
      }
      options.screenshot.frames = value;
    } else if (arg == "--screenshot-dir") {
      const char *value = read_value();
      if (value == nullptr) {
        return fail("missing value for --screenshot-dir");
      }
      options.screenshot.directory = value;
    } else if (arg == "--screenshot-format") {
      const char *value = read_value();
      if (value == nullptr) {
        return fail("missing value for --screenshot-format");
      }
      options.screenshot.format = value;
    } else {
      vkr::log::Error("unknown argument '{}'", arg);
      PrintUsage();
      return std::nullopt;
    }
  }

  if (options.model_path.empty() && options.scene_path.empty()) {
    return fail("missing required option --model <scene.gltf|scene.glb> or --scene <file>");
  }
  return options;
}

}  // namespace vkr
