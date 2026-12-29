#include <cstdio>
#include <string>

#include "world/SceneSchema.hpp"

auto main(int argc, char **argv) -> int {
  std::string schema;
  if (!vkr::WriteSceneSchema(schema)) {
    std::fprintf(stderr, "failed to generate scene schema\n");
    return 1;
  }
  if (argc > 1) {
    std::FILE *file = std::fopen(argv[1], "wb");
    if (file == nullptr) {
      std::fprintf(stderr, "failed to open '%s' for writing\n", argv[1]);
      return 1;
    }
    const std::size_t written =
        schema.empty() ? 0 : std::fwrite(schema.data(), 1, schema.size(), file);
    const bool closed = std::fclose(file) == 0;
    if (written != schema.size() || !closed) {
      std::fprintf(stderr, "failed to write '%s'\n", argv[1]);
      return 1;
    }
    return 0;
  }
  if (schema.empty() || std::fwrite(schema.data(), 1, schema.size(), stdout) != schema.size()) {
    return 1;
  }
  return 0;
}
