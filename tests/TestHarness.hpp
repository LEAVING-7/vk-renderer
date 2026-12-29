#pragma once

#include <cstdio>

namespace vkr::test {

using TestFunction = void (*)();

auto Register(const char *name, TestFunction function) -> int;
void Fail(const char *file, int line, const char *expression);
void CheckNear(const char *file, int line, const char *expression, double actual, double expected,
               double epsilon);

}  // namespace vkr::test

#define VKR_TEST(name)                                                                  \
  static void name();                                                                   \
  static const int name##_registration = ::vkr::test::Register(#name, &name);           \
  void name()

#define VKR_REQUIRE(expression)                                     \
  do {                                                              \
    if (!(expression)) {                                            \
      ::vkr::test::Fail(__FILE__, __LINE__, #expression);           \
      return;                                                       \
    }                                                               \
  } while (false)

#define VKR_CHECK(expression)                                       \
  do {                                                              \
    if (!(expression)) {                                            \
      ::vkr::test::Fail(__FILE__, __LINE__, #expression);           \
    }                                                               \
  } while (false)

#define VKR_CHECK_NEAR(actual, expected, epsilon)                                        \
  ::vkr::test::CheckNear(__FILE__, __LINE__, #actual " ~= " #expected,                   \
                         static_cast<double>(actual), static_cast<double>(expected),     \
                         static_cast<double>(epsilon))
