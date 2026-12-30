#include <doctest/doctest.h>

import std;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::Children;
using aegis::Parent;
using aegis::Siblings;
using aegis::world::Entity;
using aegis::world::HierarchyError;
using aegis::world::Registry;

// Bound for the list walks, so a corrupted (cyclic) sibling list fails a check instead of hanging.
constexpr std::size_t maxWalk = 16;

// The child list walked forward from Children::first.
auto childrenOf(Registry& registry, Entity entity) -> std::vector<Entity>
{
    std::vector<Entity> children;
    for (Entity child = registry.get<Children>(entity).first; child && children.size() < maxWalk;
        child = registry.get<Siblings>(child).next)
    {
        children.push_back(child);
    }
    return children;
}

// The child list walked backward from Children::last.
auto childrenOfReversed(Registry& registry, Entity entity) -> std::vector<Entity>
{
    std::vector<Entity> children;
    for (Entity child = registry.get<Children>(entity).last; child && children.size() < maxWalk;
        child = registry.get<Siblings>(child).prev)
    {
        children.push_back(child);
    }
    return children;
}

// Checks that the entity's child list holds exactly `expected`, in order: count, both walk
// directions, and each child's Parent.
void checkChildren(Registry& registry, Entity entity, std::vector<Entity> expected)
{
    CHECK(registry.get<Children>(entity).count == expected.size());
    CHECK(childrenOf(registry, entity) == expected);
    for (auto child : expected)
    {
        CHECK(registry.get<Parent>(child).entity == entity);
    }
    std::ranges::reverse(expected);
    CHECK(childrenOfReversed(registry, entity) == expected);
}

// Checks that the entity has no parent and no siblings, as after create().
void checkDetached(Registry& registry, Entity entity)
{
    CHECK(registry.get<Parent>(entity).entity == Entity{});
    CHECK(registry.get<Siblings>(entity).next == Entity{});
    CHECK(registry.get<Siblings>(entity).prev == Entity{});
}
}

TEST_SUITE("world::Registry")
{
    TEST_CASE("links children in the order they are added")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto first = registry.create("first");
        const auto second = registry.create("second");
        const auto third = registry.create("third");

        REQUIRE(registry.setParent(first, parent));
        REQUIRE(registry.addChild(parent, second));
        REQUIRE(registry.setParent(third, parent));

        checkChildren(registry, parent, { first, second, third });
        checkDetached(registry, parent);

        SUBCASE("ignores setting the current parent again")
        {
            REQUIRE(registry.setParent(second, parent));
            checkChildren(registry, parent, { first, second, third });
        }
    }

    TEST_CASE("destroyKeepingChildren makes the children roots")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto first = registry.create("first");
        const auto second = registry.create("second");
        REQUIRE(registry.setParent(first, parent));
        REQUIRE(registry.setParent(second, parent));

        registry.destroyKeepingChildren(parent);

        CHECK_FALSE(registry.valid(parent));
        REQUIRE(registry.valid(first));
        REQUIRE(registry.valid(second));
        checkDetached(registry, first);
        checkDetached(registry, second);
    }

    TEST_CASE("destroy destroys the root and its descendants, deepest first")
    {
        Registry registry;
        const auto outside = registry.create("outside");
        const auto root = registry.create("root");
        const auto child = registry.create("child");
        const auto grandchild = registry.create("grandchild");
        REQUIRE(registry.setParent(root, outside));
        REQUIRE(registry.setParent(child, root));
        REQUIRE(registry.setParent(grandchild, child));
        std::vector<std::string> order;
        registry.addDestroyListener(&order, [&order](Registry& r, Entity e) { order.push_back(r.get<aegis::Name>(e).name); });

        registry.destroy(root);

        CHECK(order == std::vector<std::string>{ "grandchild", "child", "root" });
        CHECK(registry.valid(outside));
        CHECK(registry.get<aegis::Children>(outside).first == Entity{});
        CHECK(registry.entityCount() == 1);
    }

    TEST_CASE("destroy calls the listener once per entity when the listener destroys entities of the subtree")
    {
        Registry registry;
        const auto root = registry.create("root");
        const auto first = registry.create("first");
        const auto second = registry.create("second");
        const auto below = registry.create("below first");
        REQUIRE(registry.setParent(first, root));
        REQUIRE(registry.setParent(second, root));
        REQUIRE(registry.setParent(below, first));
        std::string trigger;
        Entity target;
        std::vector<std::string> order;
        registry.addDestroyListener(&order, [&](Registry& r, Entity e) {
            const auto name = r.get<aegis::Name>(e).name;
            order.push_back(name);
            if (name == trigger)
                r.destroy(target);
        });

        SUBCASE("a sibling")
        {
            trigger = "second";
            target = first;
            // The walk skips "first" afterwards
            registry.destroy(root);
            CHECK(order == std::vector<std::string>{ "below first", "second", "first", "root" });
        }
        SUBCASE("the parent")
        {
            trigger = "second";
            target = root;
            registry.destroy(second);
            CHECK(order == std::vector<std::string>{ "second", "below first", "first", "root" });
        }
        SUBCASE("the dying entity itself")
        {
            trigger = "second";
            target = second;
            registry.destroy(root);
            CHECK(order == std::vector<std::string>{ "below first", "second", "first", "root" });
        }
        CHECK(registry.entityCount() == 0);
    }

    TEST_CASE("destroyKeepingChildren keeps the children when a listener destroys the parent")
    {
        Registry registry;
        const auto root = registry.create("root");
        const auto dying = registry.create("dying");
        const auto kept = registry.create("kept");
        REQUIRE(registry.setParent(dying, root));
        REQUIRE(registry.setParent(kept, dying));
        registry.addDestroyListener(&registry, [&](Registry& r, Entity e) {
            if (e == dying)
                r.destroy(root);
        });

        registry.destroyKeepingChildren(dying);

        CHECK(registry.entityCount() == 1);
        REQUIRE(registry.valid(kept));
        checkDetached(registry, kept);
    }

    TEST_CASE("an entity that a destroy listener puts below a dying one stays alive as a root")
    {
        Registry registry;
        const auto root = registry.create("root");
        const auto child = registry.create("child");
        REQUIRE(registry.setParent(child, root));
        std::vector<Entity> added;
        registry.addDestroyListener(&added, [&added](Registry& r, Entity e) {
            added.push_back(r.create("added"));
            CHECK(r.setParent(added.back(), e));
        });

        registry.destroy(root);

        REQUIRE(added.size() == 2); // Once for the child, once for the root
        CHECK(registry.entityCount() == 2);
        for (const auto entity : added)
        {
            REQUIRE(registry.valid(entity));
            checkDetached(registry, entity);
        }
    }

    TEST_CASE("unlinks a removed child and keeps its siblings linked")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto other = registry.create("other");
        const std::vector children{ registry.create("first"), registry.create("middle"), registry.create("last") };
        for (auto child : children)
        {
            REQUIRE(registry.setParent(child, parent));
        }

        auto removeAndCheck = [&](std::size_t index) {
            const auto removed = children[index];
            auto remaining = children;
            remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(index));

            REQUIRE(registry.removeParent(removed));
            checkChildren(registry, parent, remaining);
            checkDetached(registry, removed);

            // The removed child carries no stale sibling into its next parent's list.
            REQUIRE(registry.setParent(removed, other));
            checkChildren(registry, other, { removed });
            checkChildren(registry, parent, remaining);
        };

        SUBCASE("first")
        {
            removeAndCheck(0);
        }
        SUBCASE("middle")
        {
            removeAndCheck(1);
        }
        SUBCASE("last")
        {
            removeAndCheck(2);
        }
    }

    TEST_CASE("keeps both child lists consistent when a child is reparented")
    {
        Registry registry;
        const auto oldParent = registry.create("old parent");
        const auto newParent = registry.create("new parent");
        const auto child = registry.create("child");
        const auto oldSibling = registry.create("old sibling");
        const auto newSibling = registry.create("new sibling");

        SUBCASE("an only child")
        {
            REQUIRE(registry.setParent(child, oldParent));
            CHECK(registry.setParent(child, newParent));
            REQUIRE(registry.setParent(newSibling, newParent));

            checkChildren(registry, oldParent, {});
            checkChildren(registry, newParent, { child, newSibling });
        }

        SUBCASE("a child between siblings")
        {
            const auto lastSibling = registry.create("last sibling");
            REQUIRE(registry.setParent(oldSibling, oldParent));
            REQUIRE(registry.setParent(child, oldParent));
            REQUIRE(registry.setParent(lastSibling, oldParent));
            REQUIRE(registry.setParent(newSibling, newParent));

            CHECK(registry.addChild(newParent, child));

            checkChildren(registry, oldParent, { oldSibling, lastSibling });
            checkChildren(registry, newParent, { newSibling, child });
        }

        SUBCASE("then the old parent is destroyed")
        {
            REQUIRE(registry.setParent(child, oldParent));
            REQUIRE(registry.setParent(oldSibling, oldParent));
            REQUIRE(registry.setParent(child, newParent));
            REQUIRE(registry.setParent(newSibling, newParent));

            registry.destroyKeepingChildren(oldParent);

            checkDetached(registry, oldSibling);
            checkChildren(registry, newParent, { child, newSibling });
        }
    }

    TEST_CASE("rejects a parent that is the entity itself or one of its descendants")
    {
        Registry registry;
        const auto root = registry.create("root");
        const auto child = registry.create("child");
        const auto grandchild = registry.create("grandchild");
        REQUIRE(registry.setParent(child, root));
        REQUIRE(registry.setParent(grandchild, child));

        SUBCASE("itself")
        {
            CHECK_FALSE(registry.setParent(root, root));
            CHECK_FALSE(registry.addChild(child, child));
        }
        SUBCASE("a child")
        {
            CHECK_FALSE(registry.setParent(root, child));
        }
        SUBCASE("a grandchild")
        {
            CHECK_FALSE(registry.setParent(root, grandchild));
            CHECK_FALSE(registry.addChild(grandchild, root));
        }

        // The hierarchy is unchanged.
        checkDetached(registry, root);
        checkChildren(registry, root, { child });
        checkChildren(registry, child, { grandchild });
        checkChildren(registry, grandchild, {});

        SUBCASE("but accepts an ancestor that is not a descendant")
        {
            CHECK(registry.setParent(grandchild, root));
            checkChildren(registry, root, { child, grandchild });
            checkChildren(registry, child, {});
        }
    }

    TEST_CASE("inserts a child at an index among its siblings")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto first = registry.create("first");
        const auto second = registry.create("second");
        const auto inserted = registry.create("inserted");
        REQUIRE(registry.setParent(first, parent));
        REQUIRE(registry.setParent(second, parent));

        SUBCASE("at the front")
        {
            CHECK(registry.insertChild(parent, inserted, 0));
            checkChildren(registry, parent, { inserted, first, second });
        }
        SUBCASE("in the middle")
        {
            CHECK(registry.insertChild(parent, inserted, 1));
            checkChildren(registry, parent, { first, inserted, second });
        }
        SUBCASE("at the end")
        {
            CHECK(registry.insertChild(parent, inserted, 2));
            checkChildren(registry, parent, { first, second, inserted });
        }
        SUBCASE("past the end")
        {
            CHECK(registry.insertChild(parent, inserted, 99));
            checkChildren(registry, parent, { first, second, inserted });
        }
        SUBCASE("into a parent without children")
        {
            CHECK(registry.insertChild(inserted, first, 0));
            checkChildren(registry, inserted, { first });
            checkChildren(registry, parent, { second });
        }
        SUBCASE("moving it from another parent")
        {
            const auto other = registry.create("other");
            REQUIRE(registry.setParent(inserted, other));
            CHECK(registry.insertChild(parent, inserted, 1));
            checkChildren(registry, parent, { first, inserted, second });
            checkChildren(registry, other, {});
        }
    }

    TEST_CASE("moves a child within its own parent")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto a = registry.create("a");
        const auto b = registry.create("b");
        const auto c = registry.create("c");
        REQUIRE(registry.setParent(a, parent));
        REQUIRE(registry.setParent(b, parent));
        REQUIRE(registry.setParent(c, parent));

        SUBCASE("to the front")
        {
            CHECK(registry.insertChild(parent, c, 0));
            checkChildren(registry, parent, { c, a, b });
        }
        SUBCASE("to the end")
        {
            CHECK(registry.insertChild(parent, a, 2));
            checkChildren(registry, parent, { b, c, a });
        }
        SUBCASE("to where it is")
        {
            CHECK(registry.insertChild(parent, b, 1));
            checkChildren(registry, parent, { a, b, c });
        }
    }

    TEST_CASE("rejects inserting an ancestor below its descendant")
    {
        Registry registry;
        const auto root = registry.create("root");
        const auto child = registry.create("child");
        const auto grandchild = registry.create("grandchild");
        REQUIRE(registry.setParent(child, root));
        REQUIRE(registry.setParent(grandchild, child));

        auto result = registry.insertChild(grandchild, root, 0);
        REQUIRE_FALSE(result);
        CHECK(result.error() == aegis::world::HierarchyError::Cycle);
        CHECK_FALSE(registry.insertChild(child, child, 0));
        checkDetached(registry, root);
        checkChildren(registry, root, { child });
        checkChildren(registry, child, { grandchild });
    }

    TEST_CASE("returns an error for a null or destroyed entity and for a missing child")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto child = registry.create("child");
        const auto stranger = registry.create("stranger");
        const auto destroyed = registry.create("destroyed");
        registry.destroyKeepingChildren(destroyed);
        REQUIRE(registry.setParent(child, parent));
        using aegis::world::HierarchyError;

        CHECK(registry.insertChild(Entity{}, child, 0).error() == HierarchyError::InvalidEntity);
        CHECK(registry.insertChild(parent, Entity{}, 0).error() == HierarchyError::InvalidEntity);
        CHECK(registry.addChild(parent, destroyed).error() == HierarchyError::InvalidEntity);
        CHECK(registry.setParent(child, Entity{}).error() == HierarchyError::InvalidEntity);
        CHECK(registry.removeParent(Entity{}).error() == HierarchyError::InvalidEntity);
        CHECK(registry.removeChild(parent, Entity{}).error() == HierarchyError::InvalidEntity);
        CHECK(registry.removeChild(Entity{}, child).error() == HierarchyError::InvalidEntity);
        CHECK(registry.removeChildren(destroyed).error() == HierarchyError::InvalidEntity);
        CHECK(registry.removeChild(parent, stranger).error() == HierarchyError::NotChild);
        checkChildren(registry, parent, { child });
    }

    TEST_CASE("does not count destroyed entities")
    {
        Registry registry;
        const auto first = registry.create();
        registry.create();
        registry.create();
        CHECK(registry.entityCount() == 3);

        registry.destroyKeepingChildren(first);
        CHECK(registry.entityCount() == 2);

        registry.create(); // Recycles the destroyed id
        CHECK(registry.entityCount() == 3);
    }

    TEST_CASE("valid is true only for live entities")
    {
        Registry registry;
        const auto entity = registry.create();
        CHECK(registry.valid(entity));
        CHECK(!registry.valid(Entity{}));

        registry.destroyKeepingChildren(entity);
        CHECK(!registry.valid(entity));
        registry.create(); // Recycles the id with a new version
        CHECK(!registry.valid(entity));
    }

    TEST_CASE("markStaticDirty tags the entity and leaves the static version alone")
    {
        Registry registry;
        const auto entity = registry.create();
        registry.remove<aegis::StaticDirtyTag>(entity); // A new entity is marked
        const auto before = registry.staticVersion();

        registry.markStaticDirty(entity);
        CHECK(registry.has<aegis::StaticDirtyTag>(entity));
        registry.markStaticDirty(entity); // Marking again is fine
        CHECK(registry.has<aegis::StaticDirtyTag>(entity));
        CHECK(registry.staticVersion() == before);
    }

    TEST_CASE("markStaticDirty ignores a null or destroyed entity")
    {
        Registry registry;
        const auto entity = registry.create();
        registry.destroyKeepingChildren(entity);
        const auto before = registry.staticVersion();

        registry.markStaticDirty(Entity{});
        registry.markStaticDirty(entity);
        CHECK(registry.staticVersion() == before);
    }

    TEST_CASE("invalidateStatic moves the static version")
    {
        Registry registry;
        const auto before = registry.staticVersion();
        registry.invalidateStatic();
        CHECK(registry.staticVersion() != before);
    }

    TEST_CASE("a Camera brings its CameraMatrices and takes them when removed")
    {
        Registry registry;
        const auto camera = registry.create();
        CHECK(!registry.has<aegis::CameraMatrices>(camera));

        registry.add<aegis::Camera>(camera);
        REQUIRE(registry.has<aegis::CameraMatrices>(camera));
        registry.get<aegis::CameraMatrices>(camera).aspect = 2.0f;

        registry.remove<aegis::Camera>(camera);
        CHECK(!registry.has<aegis::CameraMatrices>(camera));
    }

    TEST_CASE("destroying a camera's entity destroys its CameraMatrices")
    {
        Registry registry;
        const auto camera = registry.create();
        registry.add<aegis::Camera>(camera);
        registry.destroyKeepingChildren(camera);

        CHECK(registry.view<aegis::CameraMatrices>().size() == 0);
    }
}

TEST_SUITE("world::Registry hierarchy reads")
{
    TEST_CASE("parent is null for a root and the parent for a child")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto child = registry.create("child");
        REQUIRE(registry.setParent(child, parent));

        CHECK(registry.parent(parent) == Entity{});
        CHECK(registry.parent(child) == parent);

        SUBCASE("and null again after removeParent")
        {
            REQUIRE(registry.removeParent(child));
            CHECK(registry.parent(child) == Entity{});
        }
    }

    TEST_CASE("children is empty for a leaf")
    {
        Registry registry;
        const auto leaf = registry.create("leaf");

        CHECK(registry.children(leaf).empty());
        CHECK(std::ranges::to<std::vector>(registry.children(leaf)).empty());
    }

    TEST_CASE("children lists a parent's children in link order")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto first = registry.create("first");
        const auto second = registry.create("second");
        const auto third = registry.create("third");
        REQUIRE(registry.setParent(first, parent));
        REQUIRE(registry.setParent(second, parent));
        REQUIRE(registry.setParent(third, parent));

        CHECK(std::ranges::to<std::vector>(registry.children(parent)) == std::vector{ first, second, third });

        SUBCASE("also after insertChild reordered them")
        {
            REQUIRE(registry.insertChild(parent, third, 0));
            REQUIRE(registry.insertChild(parent, first, 1));

            std::vector<Entity> visited;
            for (const auto child : registry.children(parent))
                visited.push_back(child);
            CHECK(visited == std::vector{ third, first, second });
            CHECK(visited == childrenOf(registry, parent));
        }
    }

    TEST_CASE("subtree of a leaf is the leaf")
    {
        Registry registry;
        const auto leaf = registry.create("leaf");

        CHECK(registry.subtree(leaf) == std::vector{ leaf });
    }

    TEST_CASE("subtree lists parents before their children and siblings first to last")
    {
        // root -> a -> (a1, a2), root -> b -> b1, and an entity outside the subtree
        Registry registry;
        const auto outside = registry.create("outside");
        const auto root = registry.create("root");
        const auto a = registry.create("a");
        const auto b = registry.create("b");
        const auto a1 = registry.create("a1");
        const auto a2 = registry.create("a2");
        const auto b1 = registry.create("b1");
        REQUIRE(registry.setParent(root, outside));
        REQUIRE(registry.setParent(a, root));
        REQUIRE(registry.setParent(b, root));
        REQUIRE(registry.setParent(a1, a));
        REQUIRE(registry.setParent(a2, a));
        REQUIRE(registry.setParent(b1, b));

        CHECK(registry.subtree(root) == std::vector{ root, a, a1, a2, b, b1 });
        CHECK(registry.subtree(b) == std::vector{ b, b1 });
    }
}

TEST_SUITE("world::Registry::hierarchyVersion")
{
    TEST_CASE("moves when an entity is created or destroyed")
    {
        Registry registry;
        const auto empty = registry.hierarchyVersion();
        const auto entity = registry.create("A");
        const auto created = registry.hierarchyVersion();
        CHECK(created != empty);

        registry.destroyKeepingChildren(entity);
        CHECK(registry.hierarchyVersion() != created);
    }

    TEST_CASE("moves when an entity is reparented, detached or reordered")
    {
        Registry registry;
        const auto parent = registry.create("Parent");
        const auto first = registry.create("First");
        const auto second = registry.create("Second");

        auto before = registry.hierarchyVersion();
        REQUIRE(registry.setParent(first, parent).has_value());
        CHECK(registry.hierarchyVersion() != before);

        REQUIRE(registry.setParent(second, parent).has_value());
        before = registry.hierarchyVersion();
        REQUIRE(registry.insertChild(parent, second, 0).has_value());
        CHECK(registry.hierarchyVersion() != before);

        before = registry.hierarchyVersion();
        REQUIRE(registry.removeParent(first).has_value());
        CHECK(registry.hierarchyVersion() != before);

        before = registry.hierarchyVersion();
        REQUIRE(registry.removeChildren(parent).has_value());
        CHECK(registry.hierarchyVersion() != before);
    }

    TEST_CASE("moves when the entities are cleared")
    {
        Registry registry;
        registry.create();
        const auto before = registry.hierarchyVersion();
        registry.clear();
        CHECK(registry.hierarchyVersion() != before);
    }

    TEST_CASE("stays the same on a Transform write and on a refused change")
    {
        Registry registry;
        const auto parent = registry.create("Parent");
        const auto child = registry.create("Child");
        REQUIRE(registry.setParent(child, parent).has_value());
        const auto before = registry.hierarchyVersion();

        registry.get<aegis::Transform>(child).location = math::Float3{ 1.0f, 2.0f, 3.0f };
        registry.markStaticDirty(child);
        CHECK(registry.setParent(parent, child).error() == HierarchyError::Cycle);
        CHECK(registry.setParent(child, parent).has_value()); // Its parent already
        CHECK(registry.hierarchyVersion() == before);
    }

    TEST_CASE("invalidateHierarchy moves it, for a name written in place")
    {
        Registry registry;
        const auto entity = registry.create("Old");
        const auto before = registry.hierarchyVersion();
        registry.get<aegis::Name>(entity).name = "New";
        registry.invalidateHierarchy();
        CHECK(registry.hierarchyVersion() != before);
    }

    TEST_CASE("differs between registries, so a cache of one notices another")
    {
        const Registry first;
        const Registry second;
        CHECK(first.hierarchyVersion() != second.hierarchyVersion());
    }
}

TEST_SUITE("world::Registry context")
{
    struct Service
    {
        int value{ 0 };
    };

    TEST_CASE("a context value is found by its type until it is erased")
    {
        Registry registry;
        CHECK(registry.context<Service>() == nullptr);

        Service service{ 1 };
        registry.setContext(service);
        CHECK(registry.context<Service>() == &service);

        Service other{ 2 };
        registry.setContext(other);
        CHECK(registry.context<Service>() == &other);

        registry.eraseContext<Service>();
        CHECK(registry.context<Service>() == nullptr);
        registry.eraseContext<Service>(); // Erasing what is not there does nothing
    }

    TEST_CASE("clearing the entities keeps the context")
    {
        Registry registry;
        Service service;
        registry.setContext(service);
        registry.create("Entity");
        registry.clear();
        CHECK(registry.context<Service>() == &service);
    }
}
