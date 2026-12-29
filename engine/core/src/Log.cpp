#include "core/Log.hpp"

namespace vkr::log {

void FrameworkDiagnostic(void * /*user_data*/, VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                         VkDebugUtilsMessageTypeFlagsEXT /*type*/, const char *message) {
  const bool is_error =
      (static_cast<std::uint32_t>(severity)
       & static_cast<std::uint32_t>(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT))
      != 0;
  std::fprintf(stderr, "[vkr][%s] %s\n", is_error ? "error" : "warn",
               message != nullptr ? message : "");
}

}  // namespace vkr::log
