#pragma once

#include <cstdio>
#include <format>
#include <string>
#include <utility>

#include <volk.h>

namespace vkr::log {

// Application logging: the single diagnostics outlet for renderer code.
// Framework (vkwrap) diagnostics with an instance/device context are
// rerouted here through FrameworkDiagnostic (registered as the instance
// DiagnosticSink at creation), so app code never needs vkw::ReportError.
template <typename... Args>
void Error(std::format_string<Args...> fmt, Args &&...args) {
  const std::string message = std::format(fmt, std::forward<Args>(args)...);
  std::fprintf(stderr, "[vkr][error] %s\n", message.c_str());
}

template <typename... Args>
void Warning(std::format_string<Args...> fmt, Args &&...args) {
  const std::string message = std::format(fmt, std::forward<Args>(args)...);
  std::fprintf(stderr, "[vkr][warn] %s\n", message.c_str());
}

// vkw::DiagnosticSink::Callback entry point: receives already-formatted
// framework messages (including forwarded validation-layer messages) and
// mirrors them to stderr with the application prefix.
void FrameworkDiagnostic(void *user_data, VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                         VkDebugUtilsMessageTypeFlagsEXT type, const char *message);

}  // namespace vkr::log
