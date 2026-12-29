#pragma once

#include <string>

namespace vkr {

// Generates the checked-in JSON Schema for .vkrscene documents from the Glaze
// DTOs (pretty JSON with a trailing newline). Returns false on failure.
auto WriteSceneSchema(std::string &out) -> bool;

}  // namespace vkr
