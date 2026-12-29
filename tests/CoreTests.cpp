#include "TestHarness.hpp"

#include "core/Grow.hpp"
#include "core/Handle.hpp"

namespace vkr::test {
namespace {

struct DummyTag {};

}  // namespace

VKR_TEST(HandleTableRejectsStaleHandles) {
  HandleTable<DummyTag, int> table;
  const Handle<DummyTag> first = table.Create(10);
  VKR_REQUIRE(first.index == 0);
  VKR_REQUIRE(first.generation == 1);
  VKR_REQUIRE(table.Contains(first));
  VKR_REQUIRE(table.Get(first) != nullptr && *table.Get(first) == 10);

  table.Destroy(first);
  VKR_CHECK(!table.Contains(first));
  VKR_CHECK(table.Get(first) == nullptr);

  const Handle<DummyTag> second = table.Create(20);
  VKR_CHECK(second.index == first.index);
  VKR_CHECK(second.generation == first.generation + 1);
  VKR_CHECK(!table.Contains(first));
  VKR_CHECK(table.Contains(second));
  VKR_REQUIRE(table.Get(second) != nullptr && *table.Get(second) == 20);

  // Destroying a stale handle must not touch the reused slot.
  table.Destroy(first);
  VKR_CHECK(table.Contains(second));
  VKR_CHECK(table.Get(second) != nullptr && *table.Get(second) == 20);

  int moved = 0;
  VKR_CHECK(table.Take(second, moved));
  VKR_CHECK(moved == 20);
  VKR_CHECK(!table.Contains(second));
}

VKR_TEST(HandleGenerationWrapsWithoutZero) {
  HandleTable<DummyTag, int> table;
  Handle<DummyTag> handle = table.Create(1);
  for (std::uint32_t i = 0; i < 70000; ++i) {
    table.Destroy(handle);
    handle = table.Create(static_cast<int>(i));
    VKR_CHECK(handle.generation != 0);
  }
}

VKR_TEST(GrowCapacityUsesPowerOfTwoGrowth) {
  VKR_CHECK(GrowCapacity(0) == 64U);
  VKR_CHECK(GrowCapacity(1) == 64U);
  VKR_CHECK(GrowCapacity(64) == 64U);
  VKR_CHECK(GrowCapacity(65) == 128U);
  VKR_CHECK(GrowCapacity(128) == 128U);
  VKR_CHECK(GrowCapacity(129) == 256U);
  VKR_CHECK(GrowCapacity(1000) == 1024U);
  VKR_CHECK(GrowCapacity(1025) == 2048U);
  VKR_CHECK(GrowCapacity(1U << 30) == (1U << 30));
  VKR_CHECK(GrowCapacity(0xFFFFFFFFU) == 0xFFFFFFFFU);
}

}  // namespace vkr::test
