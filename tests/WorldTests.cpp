#include <doctest/doctest.h>

#include <algorithm>

#include "core/Log.hpp"
#include "world/TransformSystem.hpp"
#include "world/World.hpp"

namespace vkr::test {
namespace {

auto HasChild(const World &world, entt::entity parent, entt::entity child) -> bool {
  const Children *children = world.Registry().try_get<Children>(parent);
  return children != nullptr
         && std::find(children->value.begin(), children->value.end(), child) != children->value.end();
}

}  // namespace

TEST_CASE("TransformSystemPropagatesHierarchy") {
  World world;
  const entt::entity parent = world.CreateEntity("Parent");
  const entt::entity child = world.CreateEntity("Child");
  const entt::entity grandchild = world.CreateEntity("Grandchild");
  world.SetParent(child, parent);
  world.SetParent(grandchild, child);

  LocalTransform parent_local;
  parent_local.translation = {1.0F, 0.0F, 0.0F};
  world.Registry().get<LocalTransform>(parent) = parent_local;
  LocalTransform child_local;
  child_local.translation = {0.0F, 2.0F, 0.0F};
  world.Registry().get<LocalTransform>(child) = child_local;
  LocalTransform grandchild_local;
  grandchild_local.translation = {0.0F, 0.0F, 3.0F};
  world.Registry().get<LocalTransform>(grandchild) = grandchild_local;
  world.MarkTransformDirty(parent);

  TransformSystem{}.Propagate(world);
  CHECK(world.Registry().view<DirtyTransform>().empty());

  const glm::vec4 child_origin = world.WorldMatrix(child) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F);
  CHECK((child_origin.x) == doctest::Approx(1.0F).epsilon(1e-5F));
  CHECK((child_origin.y) == doctest::Approx(2.0F).epsilon(1e-5F));
  const glm::vec4 grandchild_origin =
      world.WorldMatrix(grandchild) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F);
  CHECK((grandchild_origin.x) == doctest::Approx(1.0F).epsilon(1e-5F));
  CHECK((grandchild_origin.y) == doctest::Approx(2.0F).epsilon(1e-5F));
  CHECK((grandchild_origin.z) == doctest::Approx(3.0F).epsilon(1e-5F));

  // Only the dirty subtree is recomputed; the parent change must propagate to
  // descendants marked dirty by MarkTransformDirty.
  parent_local.translation = {5.0F, 0.0F, 0.0F};
  world.Registry().get<LocalTransform>(parent) = parent_local;
  world.MarkTransformDirty(parent);
  CHECK(world.Registry().all_of<DirtyTransform>(grandchild));
  TransformSystem{}.Propagate(world);
  const glm::vec4 moved =
      world.WorldMatrix(grandchild) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F);
  CHECK((moved.x) == doctest::Approx(5.0F).epsilon(1e-5F));
  CHECK((moved.y) == doctest::Approx(2.0F).epsilon(1e-5F));
  CHECK((moved.z) == doctest::Approx(3.0F).epsilon(1e-5F));
}

TEST_CASE("SetParentRejectsCycles") {
  World world;
  const entt::entity a = world.CreateEntity("a");
  const entt::entity b = world.CreateEntity("b");
  const entt::entity c = world.CreateEntity("c");
  world.SetParent(b, a);
  world.SetParent(c, b);
  REQUIRE(HasChild(world, a, b));
  REQUIRE(HasChild(world, b, c));

  // a is an ancestor of c: parenting a under c must be rejected.
  world.SetParent(a, c);
  CHECK(!world.Registry().all_of<Parent>(a));
  CHECK(!HasChild(world, c, a));

  // b is an ancestor of c: parenting b under c must be rejected.
  world.SetParent(b, c);
  const Parent *b_parent = world.Registry().try_get<Parent>(b);
  REQUIRE(b_parent != nullptr);
  CHECK(b_parent->value == a);
  CHECK(!HasChild(world, c, b));

  // Self-parenting is rejected as well.
  world.SetParent(c, c);
  const Parent *c_parent = world.Registry().try_get<Parent>(c);
  REQUIRE(c_parent != nullptr);
  CHECK(c_parent->value == b);

  // The hierarchy must remain acyclic for dirty propagation and destruction.
  world.Registry().get<LocalTransform>(a).translation = {1.0F, 2.0F, 3.0F};
  world.MarkTransformDirty(a);
  TransformSystem{}.Propagate(world);
  CHECK(world.Registry().valid(a));
  CHECK(world.Registry().valid(b));
  CHECK(world.Registry().valid(c));
  world.DestroyEntity(a);
  CHECK(!world.Registry().valid(a));
  CHECK(!world.Registry().valid(b));
  CHECK(!world.Registry().valid(c));
}

TEST_CASE("SetParentMovesChildBetweenParents") {
  World world;
  const entt::entity p1 = world.CreateEntity("p1");
  const entt::entity p2 = world.CreateEntity("p2");
  const entt::entity child = world.CreateEntity("child");
  world.SetParent(child, p1);
  CHECK(HasChild(world, p1, child));

  world.SetParent(child, p2);
  CHECK(!HasChild(world, p1, child));
  CHECK(HasChild(world, p2, child));
  const Parent *parent = world.Registry().try_get<Parent>(child);
  REQUIRE(parent != nullptr);
  CHECK(parent->value == p2);

  const Parent *p1_parent = world.Registry().try_get<Parent>(p1);
  CHECK(p1_parent == nullptr);
}

TEST_CASE("VisibilityInheritsAndDestroyRemovesSubtree") {
  World world;
  const entt::entity root = world.CreateEntity("root");
  const entt::entity child = world.CreateEntity("child");
  world.SetParent(child, root);
  CHECK(world.EffectiveVisible(root));
  CHECK(world.EffectiveVisible(child));

  world.SetVisible(root, false);
  CHECK(!world.EffectiveVisible(root));
  CHECK(!world.EffectiveVisible(child));

  world.SetVisible(root, true);
  CHECK(world.EffectiveVisible(root));
  world.SetVisible(child, false);
  CHECK(world.EffectiveVisible(root));
  CHECK(!world.EffectiveVisible(child));

  const entt::entity sibling = world.CreateEntity("sibling");
  world.SetParent(sibling, root);
  world.DestroyEntity(child);
  CHECK(!world.Registry().valid(child));
  CHECK(world.Registry().valid(root));
  CHECK(world.Registry().valid(sibling));
  CHECK(!HasChild(world, root, child));
  CHECK(HasChild(world, root, sibling));
}

}  // namespace vkr::test
