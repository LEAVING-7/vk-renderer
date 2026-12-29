#include <doctest/doctest.h>

#include "core/Grow.hpp"
#include "core/Handle.hpp"
#include "core/MathUtil.hpp"

namespace vkr::test {
namespace {

struct DummyTag {};

}  // namespace

TEST_CASE("HandleTableRejectsStaleHandles") {
  HandleTable<DummyTag, int> table;
  const Handle<DummyTag> first = table.Create(10);
  REQUIRE(first.index == 0);
  REQUIRE(first.generation == 1);
  REQUIRE(table.Contains(first));
  REQUIRE(table.Get(first) != nullptr);
  REQUIRE(*table.Get(first) == 10);

  table.Destroy(first);
  CHECK(!table.Contains(first));
  CHECK(table.Get(first) == nullptr);

  const Handle<DummyTag> second = table.Create(20);
  CHECK(second.index == first.index);
  CHECK(second.generation == first.generation + 1);
  CHECK(!table.Contains(first));
  CHECK(table.Contains(second));
  REQUIRE(table.Get(second) != nullptr);
  REQUIRE(*table.Get(second) == 20);

  // Destroying a stale handle must not touch the reused slot.
  table.Destroy(first);
  CHECK(table.Contains(second));
  CHECK(table.Get(second) != nullptr);
  CHECK(*table.Get(second) == 20);

  int moved = 0;
  CHECK(table.Take(second, moved));
  CHECK(moved == 20);
  CHECK(!table.Contains(second));
}

TEST_CASE("HandleGenerationWrapsWithoutZero") {
  HandleTable<DummyTag, int> table;
  Handle<DummyTag> handle = table.Create(1);
  for (std::uint32_t i = 0; i < 70000; ++i) {
    table.Destroy(handle);
    handle = table.Create(static_cast<int>(i));
    CHECK(handle.generation != 0);
  }
}

TEST_CASE("QuatLookAlongAlignsNegativeZWithForward") {
  const glm::quat horizontal = QuatLookAlong(glm::vec3(1.0F, 0.0F, 0.0F));
  const glm::vec3 right_forward = horizontal * glm::vec3(0.0F, 0.0F, -1.0F);
  CHECK((right_forward.x) == doctest::Approx(1.0F).epsilon(1e-5F));
  CHECK((right_forward.y) == doctest::Approx(0.0F).epsilon(1e-5F));
  CHECK((right_forward.z) == doctest::Approx(0.0F).epsilon(1e-5F));
  const glm::vec3 up_after = horizontal * glm::vec3(0.0F, 1.0F, 0.0F);
  CHECK((up_after.y) == doctest::Approx(1.0F).epsilon(1e-5F));

  const glm::vec3 down(0.0F, -1.0F, 0.0F);
  const glm::quat vertical = QuatLookAlong(down);
  const glm::vec3 down_forward = vertical * glm::vec3(0.0F, 0.0F, -1.0F);
  CHECK((down_forward.x) == doctest::Approx(0.0F).epsilon(1e-5F));
  CHECK((down_forward.y) == doctest::Approx(-1.0F).epsilon(1e-5F));
  CHECK((down_forward.z) == doctest::Approx(0.0F).epsilon(1e-5F));
}

TEST_CASE("GrowCapacityUsesPowerOfTwoGrowth") {
  CHECK(GrowCapacity(0) == 64U);
  CHECK(GrowCapacity(1) == 64U);
  CHECK(GrowCapacity(64) == 64U);
  CHECK(GrowCapacity(65) == 128U);
  CHECK(GrowCapacity(128) == 128U);
  CHECK(GrowCapacity(129) == 256U);
  CHECK(GrowCapacity(1000) == 1024U);
  CHECK(GrowCapacity(1025) == 2048U);
  CHECK(GrowCapacity(1U << 30) == (1U << 30));
  CHECK(GrowCapacity(0xFFFFFFFFU) == 0xFFFFFFFFU);
}

}  // namespace vkr::test
