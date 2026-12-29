#include "TestHarness.hpp"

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

VKR_TEST(TransformSystemPropagatesHierarchy) {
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
  VKR_CHECK(world.Registry().view<DirtyTransform>().empty());

  const glm::vec4 child_origin = world.WorldMatrix(child) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F);
  VKR_CHECK_NEAR(child_origin.x, 1.0F, 1e-5F);
  VKR_CHECK_NEAR(child_origin.y, 2.0F, 1e-5F);
  const glm::vec4 grandchild_origin =
      world.WorldMatrix(grandchild) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F);
  VKR_CHECK_NEAR(grandchild_origin.x, 1.0F, 1e-5F);
  VKR_CHECK_NEAR(grandchild_origin.y, 2.0F, 1e-5F);
  VKR_CHECK_NEAR(grandchild_origin.z, 3.0F, 1e-5F);

  // Only the dirty subtree is recomputed; the parent change must propagate to
  // descendants marked dirty by MarkTransformDirty.
  parent_local.translation = {5.0F, 0.0F, 0.0F};
  world.Registry().get<LocalTransform>(parent) = parent_local;
  world.MarkTransformDirty(parent);
  VKR_CHECK(world.Registry().all_of<DirtyTransform>(grandchild));
  TransformSystem{}.Propagate(world);
  const glm::vec4 moved =
      world.WorldMatrix(grandchild) * glm::vec4(0.0F, 0.0F, 0.0F, 1.0F);
  VKR_CHECK_NEAR(moved.x, 5.0F, 1e-5F);
  VKR_CHECK_NEAR(moved.y, 2.0F, 1e-5F);
  VKR_CHECK_NEAR(moved.z, 3.0F, 1e-5F);
}

VKR_TEST(SetParentRejectsCycles) {
  World world;
  const entt::entity a = world.CreateEntity("a");
  const entt::entity b = world.CreateEntity("b");
  const entt::entity c = world.CreateEntity("c");
  world.SetParent(b, a);
  world.SetParent(c, b);
  VKR_REQUIRE(HasChild(world, a, b));
  VKR_REQUIRE(HasChild(world, b, c));

  // a is an ancestor of c: parenting a under c must be rejected.
  world.SetParent(a, c);
  VKR_CHECK(!world.Registry().all_of<Parent>(a));
  VKR_CHECK(!HasChild(world, c, a));

  // b is an ancestor of c: parenting b under c must be rejected.
  world.SetParent(b, c);
  const Parent *b_parent = world.Registry().try_get<Parent>(b);
  VKR_REQUIRE(b_parent != nullptr);
  VKR_CHECK(b_parent->value == a);
  VKR_CHECK(!HasChild(world, c, b));

  // Self-parenting is rejected as well.
  world.SetParent(c, c);
  const Parent *c_parent = world.Registry().try_get<Parent>(c);
  VKR_REQUIRE(c_parent != nullptr);
  VKR_CHECK(c_parent->value == b);

  // The hierarchy must remain acyclic for dirty propagation and destruction.
  world.Registry().get<LocalTransform>(a).translation = {1.0F, 2.0F, 3.0F};
  world.MarkTransformDirty(a);
  TransformSystem{}.Propagate(world);
  VKR_CHECK(world.Registry().valid(a));
  VKR_CHECK(world.Registry().valid(b));
  VKR_CHECK(world.Registry().valid(c));
  world.DestroyEntity(a);
  VKR_CHECK(!world.Registry().valid(a));
  VKR_CHECK(!world.Registry().valid(b));
  VKR_CHECK(!world.Registry().valid(c));
}

VKR_TEST(SetParentMovesChildBetweenParents) {
  World world;
  const entt::entity p1 = world.CreateEntity("p1");
  const entt::entity p2 = world.CreateEntity("p2");
  const entt::entity child = world.CreateEntity("child");
  world.SetParent(child, p1);
  VKR_CHECK(HasChild(world, p1, child));

  world.SetParent(child, p2);
  VKR_CHECK(!HasChild(world, p1, child));
  VKR_CHECK(HasChild(world, p2, child));
  const Parent *parent = world.Registry().try_get<Parent>(child);
  VKR_REQUIRE(parent != nullptr);
  VKR_CHECK(parent->value == p2);

  const Parent *p1_parent = world.Registry().try_get<Parent>(p1);
  VKR_CHECK(p1_parent == nullptr);
}

VKR_TEST(VisibilityInheritsAndDestroyRemovesSubtree) {
  World world;
  const entt::entity root = world.CreateEntity("root");
  const entt::entity child = world.CreateEntity("child");
  world.SetParent(child, root);
  VKR_CHECK(world.EffectiveVisible(root));
  VKR_CHECK(world.EffectiveVisible(child));

  world.SetVisible(root, false);
  VKR_CHECK(!world.EffectiveVisible(root));
  VKR_CHECK(!world.EffectiveVisible(child));

  world.SetVisible(root, true);
  VKR_CHECK(world.EffectiveVisible(root));
  world.SetVisible(child, false);
  VKR_CHECK(world.EffectiveVisible(root));
  VKR_CHECK(!world.EffectiveVisible(child));

  const entt::entity sibling = world.CreateEntity("sibling");
  world.SetParent(sibling, root);
  world.DestroyEntity(child);
  VKR_CHECK(!world.Registry().valid(child));
  VKR_CHECK(world.Registry().valid(root));
  VKR_CHECK(world.Registry().valid(sibling));
  VKR_CHECK(!HasChild(world, root, child));
  VKR_CHECK(HasChild(world, root, sibling));
}

}  // namespace vkr::test
