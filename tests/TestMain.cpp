#include "TestHarness.hpp"

#include <cmath>
#include <cstdio>
#include <exception>
#include <vector>

namespace vkr::test {
namespace {

struct TestCase {
  const char *name = nullptr;
  TestFunction function = nullptr;
};

std::vector<TestCase> &Tests() {
  static std::vector<TestCase> tests;
  return tests;
}

int g_failures = 0;

}  // namespace

auto Register(const char *name, TestFunction function) -> int {
  Tests().push_back(TestCase{.name = name, .function = function});
  return 0;
}

void Fail(const char *file, int line, const char *expression) {
  ++g_failures;
  std::fprintf(stderr, "  FAIL %s(%d): %s\n", file, line, expression);
}

void CheckNear(const char *file, int line, const char *expression, double actual, double expected,
               double epsilon) {
  if (!(std::fabs(actual - expected) <= epsilon)) {
    ++g_failures;
    std::fprintf(stderr, "  FAIL %s(%d): %s (actual %.9g, expected %.9g, eps %.9g)\n", file, line,
                 expression, actual, expected, epsilon);
  }
}

auto RunAll() -> int {
  int failed_tests = 0;
  for (const TestCase &test : Tests()) {
    const int before = g_failures;
    try {
      test.function();
    } catch (const std::exception &error) {
      ++g_failures;
      std::fprintf(stderr, "  FAIL %s threw: %s\n", test.name, error.what());
    } catch (...) {
      ++g_failures;
      std::fprintf(stderr, "  FAIL %s threw an unknown exception\n", test.name);
    }
    const bool passed = g_failures == before;
    if (!passed) {
      ++failed_tests;
    }
    std::printf("[%s] %s\n", passed ? "PASS" : "FAIL", test.name);
  }
  std::printf("%zu tests, %d failed\n", Tests().size(), failed_tests);
  return failed_tests == 0 ? 0 : 1;
}

}  // namespace vkr::test

auto main() -> int { return vkr::test::RunAll(); }
