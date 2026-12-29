#include <doctest/doctest.h>

#include "core/Grow.hpp"
#include "core/Handle.hpp"
#include "core/MathUtil.hpp"
#include "core/RangeAllocator.hpp"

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

TEST_CASE("RangeAllocatorReusesCoalescesAndKeepsOffsets") {
  RangeAllocator allocator(16);
  const RangeAllocator::Range a = allocator.Allocate(16);
  const RangeAllocator::Range b = allocator.Allocate(16);
  const RangeAllocator::Range c = allocator.Allocate(16);
  CHECK(a.offset == 0U);
  CHECK(b.offset == 16U);
  CHECK(c.offset == 32U);
  CHECK(allocator.HighWater() == 48U);
  CHECK(allocator.InUse() == 48U);
  CHECK(allocator.LiveCount() == 3U);

  // Freeing all ranges coalesces them so a larger request fits at offset 0.
  allocator.Free(a);
  allocator.Free(c);
  allocator.Free(b);
  CHECK(allocator.Empty());
  CHECK(allocator.InUse() == 0U);
  const RangeAllocator::Range merged = allocator.Allocate(48);
  CHECK(merged.offset == 0U);
  CHECK(merged.size == 48U);
  CHECK(allocator.HighWater() == 48U);

  // Over-aligned requests round their granted size up and keep offsets aligned.
  RangeAllocator aligned(16);
  const RangeAllocator::Range odd = aligned.Allocate(17);
  CHECK(odd.offset == 0U);
  CHECK(odd.size == 32U);
  const RangeAllocator::Range next = aligned.Allocate(8);
  CHECK(next.offset == 32U);
  CHECK(next.size == 16U);
  CHECK(next.offset % 16U == 0U);
  aligned.Free(odd);
  const RangeAllocator::Range reused = aligned.Allocate(16);
  CHECK(reused.offset == 0U);
  CHECK(aligned.HighWater() == 48U);

  // Freed middle ranges are reused first-fit and split cleanly.
  RangeAllocator middle(16);
  const auto first = middle.Allocate(16);
  const auto second = middle.Allocate(16);
  const auto third = middle.Allocate(16);
  middle.Free(second);
  const auto fit = middle.Allocate(16);
  CHECK(fit.offset == second.offset);
  const auto bump = middle.Allocate(16);
  CHECK(bump.offset == third.offset + third.size);
  static_cast<void>(first);
  middle.Reset();
  CHECK(middle.Empty());
  CHECK(middle.HighWater() == 0U);
}

}  // namespace vkr::test
