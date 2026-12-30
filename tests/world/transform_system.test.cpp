#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::DynamicTag;
using aegis::GlobalTransform;
using aegis::Transform;
using aegis::world::Registry;
using aegis::world::TransformSystem;

using doctest::Approx;

// Approx has a default scale of 1, so components near zero get an absolute margin too.
auto near(const math::Float3& a, const math::Float3& b) -> bool
{
    return a.x == Approx(b.x).epsilon(1e-4) && a.y == Approx(b.y).epsilon(1e-4) && a.z == Approx(b.z).epsilon(1e-4);
}

auto quarterTurnZ() -> math::Quat
{
    return math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, std::numbers::pi_v<float> / 2.0f);
}
}

TEST_SUITE("world::TransformSystem")
{
    TEST_CASE("applies the parent's rotation and scale to a child's location")
    {
        Registry registry;
        const auto parent = registry.create("parent", { 0.0f, 0.0f, 0.0f }, quarterTurnZ(), math::Float3{ 2.0f });
        const auto child = registry.create("child", { 1.0f, 0.0f, 0.0f });
        REQUIRE(registry.setParent(child, parent));

        TransformSystem system;
        system.onBegin(registry);

        const auto& global = registry.get<GlobalTransform>(child);
        CHECK(near(global.location(), { 0.0f, 2.0f, 0.0f }));
        CHECK(near(global.scale(), math::Float3{ 2.0f }));
        CHECK(near(global.rotation() * math::Float3{ 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }));
    }

    TEST_CASE("keeps the shear of a rotated child under a non-uniformly scaled parent")
    {
        Registry registry;
        const auto parent = registry.create("parent", { 1.0f, 2.0f, 3.0f }, math::Quat::identity(), math::Float3{ 1.0f, 3.0f, 1.0f });
        const auto child = registry.create("child", { 0.5f, 0.0f, 0.0f }, math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, 0.6f));
        REQUIRE(registry.setParent(child, parent));
        registry.add<DynamicTag>(child);

        TransformSystem system;
        system.onBegin(registry);
        const auto expected = registry.get<Transform>(parent).matrix() * registry.get<Transform>(child).matrix();
        CHECK(registry.get<GlobalTransform>(child).matrix == expected);

        // The child's axes are no longer perpendicular: TRS could not hold this
        CHECK(math::dot(registry.get<GlobalTransform>(child).right(), registry.get<GlobalTransform>(child).forward()) != Approx(0.0f));

        system.onUpdate(registry, 0.0f);
        CHECK(registry.get<GlobalTransform>(child).matrix == expected);
    }

    TEST_CASE("adds the parent's location and composes a chain of three")
    {
        Registry registry;
        const auto root = registry.create("root", { 10.0f, 0.0f, 0.0f }, quarterTurnZ());
        const auto middle = registry.create("middle", { 1.0f, 0.0f, 0.0f });
        const auto leaf = registry.create("leaf", { 1.0f, 0.0f, 0.0f });
        REQUIRE(registry.setParent(middle, root));
        REQUIRE(registry.setParent(leaf, middle));

        TransformSystem system;
        system.onBegin(registry);

        // middle sits at (10,1,0); leaf is one unit further along the root's rotated x axis
        CHECK(near(registry.get<GlobalTransform>(middle).location(), { 10.0f, 1.0f, 0.0f }));
        CHECK(near(registry.get<GlobalTransform>(leaf).location(), { 10.0f, 2.0f, 0.0f }));
    }

    TEST_CASE("an untagged entity moved after begin moves in the same update, with its child and grandchild")
    {
        aegis::world::World scene;
        scene.addSystem<TransformSystem>();
        auto& registry = scene.registry();
        const auto root = registry.create("root");
        const auto child = registry.create("child", { 1.0f, 0.0f, 0.0f });
        const auto grandchild = registry.create("grandchild", { 0.0f, 0.0f, 2.0f });
        REQUIRE(registry.setParent(child, root));
        REQUIRE(registry.setParent(grandchild, child));
        scene.begin();

        registry.get<Transform>(root).location = { 0.0f, 5.0f, 0.0f };
        registry.get<Transform>(root).rotation = quarterTurnZ();
        scene.update(0.0f);

        CHECK(near(registry.get<GlobalTransform>(root).location(), { 0.0f, 5.0f, 0.0f }));
        CHECK(near(registry.get<GlobalTransform>(child).location(), { 0.0f, 6.0f, 0.0f }));
        CHECK(near(registry.get<GlobalTransform>(grandchild).location(), { 0.0f, 6.0f, 2.0f }));
    }

    TEST_CASE("an untagged child follows its tagged parent, and its own Transform")
    {
        Registry registry;
        const auto parent = registry.create("parent", { 0.0f, 0.0f, 0.0f }, quarterTurnZ());
        const auto child = registry.create("child", { 1.0f, 0.0f, 0.0f });
        REQUIRE(registry.setParent(child, parent));
        registry.add<DynamicTag>(parent);
        TransformSystem system;
        system.onBegin(registry);
        CHECK(near(registry.get<GlobalTransform>(child).location(), { 0.0f, 1.0f, 0.0f }));

        registry.get<Transform>(parent).location = { 5.0f, 0.0f, 0.0f };
        system.onUpdate(registry, 0.016f);
        CHECK(near(registry.get<GlobalTransform>(child).location(), { 5.0f, 1.0f, 0.0f }));

        registry.get<Transform>(parent).location = { 6.0f, 0.0f, 0.0f };
        registry.get<Transform>(child).location = { 2.0f, 0.0f, 0.0f };
        system.onUpdate(registry, 0.016f);
        CHECK(near(registry.get<GlobalTransform>(child).location(), { 6.0f, 2.0f, 0.0f }));
    }

    TEST_CASE("recomputes only what moved and what is below it")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto moved = registry.create("moved");
        const auto below = registry.create("below");
        const auto sibling = registry.create("sibling");
        REQUIRE(registry.setParent(moved, parent));
        REQUIRE(registry.setParent(below, moved));
        REQUIRE(registry.setParent(sibling, parent));
        registry.add<DynamicTag>(sibling); // Tagged, but still
        TransformSystem system;
        system.onBegin(registry);

        // Global transforms that nothing computes: one that is recomputed loses its mark
        const math::Float4x4 mark = math::transformMatrix(math::Float3{ 100.0f }, math::Quat::identity(), math::Float3{ 1.0f });
        const auto markAll = [&] {
            for (const auto entity : { parent, moved, below, sibling })
                registry.get<GlobalTransform>(entity).matrix = mark;
        };
        const auto recomputed = [&](aegis::world::Entity entity) { return registry.get<GlobalTransform>(entity).matrix != mark; };

        markAll();
        system.onUpdate(registry, 0.0f);
        for (const auto entity : { parent, moved, below, sibling })
            CHECK(!recomputed(entity));

        registry.get<Transform>(moved).scale = math::Float3{ 2.0f };
        system.onUpdate(registry, 0.0f);
        CHECK(!recomputed(parent));
        CHECK(recomputed(moved));
        CHECK(recomputed(below));
        CHECK(!recomputed(sibling));

        markAll(); // The move is done: nothing is left over for the next update
        system.onUpdate(registry, 0.0f);
        CHECK(!recomputed(moved));
        CHECK(!recomputed(below));
    }

    TEST_CASE("a Transform with a NaN is recomputed once, not in every update")
    {
        Registry registry;
        const auto entity = registry.create("entity");
        TransformSystem system;
        system.onBegin(registry);

        registry.get<Transform>(entity).location.x = std::numeric_limits<float>::quiet_NaN();
        system.onUpdate(registry, 0.0f);
        REQUIRE(registry.has<aegis::RenderDirtyTag>(entity));
        registry.remove<aegis::RenderDirtyTag>(entity);
        system.onUpdate(registry, 0.0f);
        CHECK(!registry.has<aegis::RenderDirtyTag>(entity));
    }

    TEST_CASE("a reparented entity moves to where its new parent puts it, with what is below it")
    {
        Registry registry;
        const auto left = registry.create("left", { -10.0f, 0.0f, 0.0f });
        const auto right = registry.create("right", { 10.0f, 0.0f, 0.0f });
        const auto entity = registry.create("entity", { 0.0f, 1.0f, 0.0f });
        const auto child = registry.create("child", { 0.0f, 0.0f, 1.0f });
        REQUIRE(registry.setParent(child, entity));
        TransformSystem system;
        system.onBegin(registry);
        const auto check = [&](float x) {
            system.onUpdate(registry, 0.0f);
            CHECK(near(registry.get<GlobalTransform>(entity).location(), { x, 1.0f, 0.0f }));
            CHECK(near(registry.get<GlobalTransform>(child).location(), { x, 1.0f, 1.0f }));
        };

        REQUIRE(registry.setParent(entity, left));
        check(-10.0f);
        REQUIRE(registry.insertChild(right, entity, 0));
        check(10.0f);
        REQUIRE(registry.removeParent(entity));
        check(0.0f);
        REQUIRE(registry.setParent(entity, right));
        check(10.0f);
        REQUIRE(registry.removeChildren(right));
        check(0.0f);
        REQUIRE(registry.setParent(entity, left));
        check(-10.0f);
        registry.destroyKeepingChildren(left);
        check(0.0f);
    }
}

TEST_SUITE("world::TransformSystem static dirty")
{
    TEST_CASE("recomputes a marked static entity and its descendants, then clears the mark")
    {
        Registry registry;
        const auto parent = registry.create("parent");
        const auto child = registry.create("child", { 1.0f, 0.0f, 0.0f });
        REQUIRE(registry.setParent(child, parent));

        TransformSystem system;
        system.onBegin(registry);
        CHECK(near(registry.get<GlobalTransform>(child).location(), { 1.0f, 0.0f, 0.0f }));

        registry.get<GlobalTransform>(parent).matrix = math::Float4x4::zero(); // Unlike any that is computed
        registry.get<GlobalTransform>(child).matrix = math::Float4x4::zero();
        registry.markStaticDirty(parent);
        system.onUpdate(registry, 0.0f);

        CHECK(registry.get<GlobalTransform>(parent).matrix == math::Float4x4::identity());
        CHECK(near(registry.get<GlobalTransform>(child).location(), { 1.0f, 0.0f, 0.0f }));
        CHECK(!registry.has<aegis::StaticDirtyTag>(parent));
    }

    TEST_CASE("tags the recomputed subtree render-dirty and leaves the static version alone")
    {
        Registry registry;
        const auto root = registry.create("root");
        const auto parent = registry.create("parent");
        const auto child = registry.create("child");
        const auto grandchild = registry.create("grandchild");
        const auto sibling = registry.create("sibling");
        REQUIRE(registry.setParent(parent, root));
        REQUIRE(registry.setParent(child, parent));
        REQUIRE(registry.setParent(grandchild, child));
        REQUIRE(registry.setParent(sibling, root));

        TransformSystem system;
        system.onBegin(registry);
        registry.markStaticDirty(parent);
        const auto before = registry.staticVersion();
        system.onUpdate(registry, 0.0f);

        CHECK(registry.has<aegis::RenderDirtyTag>(parent));
        CHECK(registry.has<aegis::RenderDirtyTag>(child));
        CHECK(registry.has<aegis::RenderDirtyTag>(grandchild));
        CHECK(!registry.has<aegis::RenderDirtyTag>(root));
        CHECK(!registry.has<aegis::RenderDirtyTag>(sibling));
        CHECK(registry.staticVersion() == before);
    }

    TEST_CASE("leaves a recomputed dynamic entity without a render-dirty tag, not what is static below it")
    {
        Registry registry;
        const auto moving = registry.create("moving");
        const auto child = registry.create("child");
        REQUIRE(registry.setParent(child, moving));
        registry.add<DynamicTag>(moving);
        TransformSystem system;
        system.onBegin(registry);

        registry.get<Transform>(moving).location.x = 1.0f;
        system.onUpdate(registry, 0.0f);
        CHECK(!registry.has<aegis::RenderDirtyTag>(moving));
        CHECK(registry.has<aegis::RenderDirtyTag>(child));
    }

    TEST_CASE("an entity created after begin gets its global transform in the next update")
    {
        Registry registry;
        const auto parent = registry.create("parent", { 0.0f, 5.0f, 0.0f });
        TransformSystem system;
        system.onBegin(registry);

        const auto root = registry.create("root", { 3.0f, 0.0f, 0.0f });
        const auto child = registry.create("child", { 1.0f, 0.0f, 0.0f });
        REQUIRE(registry.setParent(child, parent));
        const auto grandchild = registry.create("grandchild", { 0.0f, 0.0f, 2.0f });
        REQUIRE(registry.setParent(grandchild, child));
        system.onUpdate(registry, 0.0f);

        CHECK(near(registry.get<GlobalTransform>(root).location(), { 3.0f, 0.0f, 0.0f }));
        CHECK(near(registry.get<GlobalTransform>(child).location(), { 1.0f, 5.0f, 0.0f }));
        CHECK(near(registry.get<GlobalTransform>(grandchild).location(), { 1.0f, 5.0f, 2.0f }));
    }

    TEST_CASE("recomputes marked entities below each other right, whichever was marked first")
    {
        for (const bool rootFirst : { true, false })
        {
            CAPTURE(rootFirst);
            Registry registry;
            const auto root = registry.create("root");
            const auto middle = registry.create("middle", { 1.0f, 0.0f, 0.0f });
            const auto leaf = registry.create("leaf", { 1.0f, 0.0f, 0.0f });
            REQUIRE(registry.setParent(middle, root));
            REQUIRE(registry.setParent(leaf, middle));
            TransformSystem system;
            system.onBegin(registry);

            registry.get<Transform>(root).location = { 0.0f, 5.0f, 0.0f };
            registry.get<Transform>(leaf).location = { 2.0f, 0.0f, 0.0f };
            registry.markStaticDirty(rootFirst ? root : leaf);
            registry.markStaticDirty(rootFirst ? leaf : root);
            system.onUpdate(registry, 0.0f);

            CHECK(near(registry.get<GlobalTransform>(middle).location(), { 1.0f, 5.0f, 0.0f }));
            CHECK(near(registry.get<GlobalTransform>(leaf).location(), { 3.0f, 5.0f, 0.0f }));
            CHECK(registry.view<aegis::StaticDirtyTag>().size() == 0);
        }
    }

    TEST_CASE("begin takes the marks of the entities it computed")
    {
        Registry registry;
        const auto entity = registry.create();
        REQUIRE(registry.has<aegis::StaticDirtyTag>(entity));

        TransformSystem system;
        system.onBegin(registry);
        CHECK(!registry.has<aegis::StaticDirtyTag>(entity));
        system.onUpdate(registry, 0.0f);
        CHECK(!registry.has<aegis::RenderDirtyTag>(entity)); // Not computed a second time
    }

    TEST_CASE("begin moves the static version")
    {
        Registry registry;
        registry.create();
        TransformSystem system;
        const auto before = registry.staticVersion();
        system.onBegin(registry);
        CHECK(registry.staticVersion() != before);
    }

    TEST_CASE("leaves the static version alone when nothing is marked")
    {
        Registry registry;
        registry.create();
        TransformSystem system;
        const auto before = registry.staticVersion();
        system.onUpdate(registry, 0.0f);
        CHECK(registry.staticVersion() == before);
    }
}

TEST_SUITE("world::globalFromTransforms")
{
    TEST_CASE("equals the GlobalTransform the TransformSystem writes at begin")
    {
        // Three levels with rotations and non-uniform scales, so the child is sheared
        Registry registry;
        const auto root = registry.create("root", { 1.0f, -2.0f, 3.0f }, quarterTurnZ(), { 2.0f, 1.0f, 0.5f });
        const auto middle = registry.create("middle", { 0.5f, 1.5f, -1.0f },
            math::Quat::fromAxisAngle(math::normalize(math::Float3{ 1.0f, 1.0f, 0.0f }), 0.7f), { 1.0f, 3.0f, 1.0f });
        const auto leaf = registry.create("leaf", { -1.0f, 0.25f, 2.0f },
            math::Quat::fromAxisAngle(math::Float3{ 1.0f, 0.0f, 0.0f }, 0.3f), { 0.5f, 0.5f, 2.0f });
        REQUIRE(registry.setParent(middle, root));
        REQUIRE(registry.setParent(leaf, middle));

        // Read before any system ran: the GlobalTransforms are still the identity
        const auto expectedRoot = aegis::world::globalFromTransforms(registry, root);
        const auto expectedMiddle = aegis::world::globalFromTransforms(registry, middle);
        const auto expectedLeaf = aegis::world::globalFromTransforms(registry, leaf);
        CHECK(registry.get<GlobalTransform>(leaf).matrix == math::Float4x4::identity());
        const auto local = [&registry](aegis::world::Entity entity) { return registry.get<Transform>(entity).matrix(); };
        CHECK(expectedLeaf.matrix == local(root) * local(middle) * local(leaf));

        TransformSystem system;
        system.onBegin(registry);

        CHECK(registry.get<GlobalTransform>(root).matrix == expectedRoot.matrix);
        CHECK(registry.get<GlobalTransform>(middle).matrix == expectedMiddle.matrix);
        CHECK(registry.get<GlobalTransform>(leaf).matrix == expectedLeaf.matrix);
        CHECK(expectedLeaf.matrix != expectedMiddle.matrix);
    }
}

TEST_SUITE("world::toLocal")
{
    TEST_CASE("is the inverse of compose")
    {
        const GlobalTransform parent{ math::transformMatrix(math::Float3{ 1.0f, -2.0f, 3.0f }, quarterTurnZ(), math::Float3{ 2.0f }) };
        const Transform local{ { 0.5f, 1.5f, -1.0f }, math::Quat::fromAxisAngle(math::normalize(math::Float3{ 1.0f, 1.0f, 0.0f }), 0.7f),
            math::Float3{ 0.5f, 0.5f, 0.5f } };

        const auto global = aegis::world::compose(parent, local);
        const auto back = aegis::world::toLocal(parent, global.matrix);

        CHECK(near(back.location, local.location));
        CHECK(near(back.scale, local.scale));
        CHECK(near(back.rotation * math::Float3{ 0.0f, 0.0f, 1.0f }, local.rotation * math::Float3{ 0.0f, 0.0f, 1.0f }));
        CHECK(near(back.rotation * math::Float3{ 1.0f, 0.0f, 0.0f }, local.rotation * math::Float3{ 1.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("returns the world matrix unchanged below an identity parent")
    {
        const Transform world{ { 3.0f, 4.0f, 5.0f }, quarterTurnZ(), { 1.0f, 2.0f, 3.0f } };

        const auto local = aegis::world::toLocal(GlobalTransform{}, world.matrix());

        CHECK(near(local.location, world.location));
        CHECK(near(local.scale, world.scale));
    }
}

TEST_SUITE("world::TransformSystem hierarchy order")
{
    TEST_CASE("a chain of three dynamic entities is right after one update, whatever order they were tagged in")
    {
        for (const bool rootFirst : { true, false })
        {
            CAPTURE(rootFirst);
            aegis::world::World scene;
            scene.addSystem<TransformSystem>();
            auto& registry = scene.registry();
            const auto root = registry.create("root");
            const auto middle = registry.create("middle", { 1.0f, 0.0f, 0.0f });
            const auto leaf = registry.create("leaf", { 1.0f, 0.0f, 0.0f });
            REQUIRE(registry.setParent(middle, root));
            REQUIRE(registry.setParent(leaf, middle));
            for (const auto entity : rootFirst ? std::array{ root, middle, leaf } : std::array{ leaf, middle, root })
                registry.add<DynamicTag>(entity);
            scene.begin();

            registry.get<Transform>(root).location = { 10.0f, 0.0f, 0.0f };
            registry.get<Transform>(root).rotation = quarterTurnZ();
            registry.get<Transform>(middle).location = { 2.0f, 0.0f, 0.0f };
            registry.get<Transform>(leaf).location = { 3.0f, 0.0f, 0.0f };
            scene.update(0.0f);

            CHECK(near(registry.get<GlobalTransform>(root).location(), { 10.0f, 0.0f, 0.0f }));
            CHECK(near(registry.get<GlobalTransform>(middle).location(), { 10.0f, 2.0f, 0.0f }));
            CHECK(near(registry.get<GlobalTransform>(leaf).location(), { 10.0f, 5.0f, 0.0f }));
        }
    }
}

TEST_SUITE("world::TransformSystem DynamicTag at run time")
{
    TEST_CASE("an entity that gains and loses its tag follows its Transform all the while")
    {
        aegis::world::World scene;
        scene.addSystem<TransformSystem>();
        auto& registry = scene.registry();
        const auto entity = registry.create("entity");
        const auto child = registry.create("child", { 1.0f, 0.0f, 0.0f });
        REQUIRE(registry.setParent(child, entity));
        scene.begin();
        const auto moveTo = [&](float x) {
            registry.get<Transform>(entity).location.x = x;
            scene.update(0.0f);
            CHECK(near(registry.get<GlobalTransform>(entity).location(), { x, 0.0f, 0.0f }));
            CHECK(near(registry.get<GlobalTransform>(child).location(), { x + 1.0f, 0.0f, 0.0f }));
        };

        moveTo(2.0f);
        registry.add<DynamicTag>(entity);
        moveTo(4.0f);
        registry.remove<DynamicTag>(entity); // Moved and made static in the same frame
        moveTo(6.0f);
        CHECK(registry.has<aegis::RenderDirtyTag>(entity));
        moveTo(8.0f);
    }

    TEST_CASE("a destroyed dynamic entity leaves nothing to recompute")
    {
        aegis::world::World scene;
        scene.addSystem<TransformSystem>();
        auto& registry = scene.registry();
        const auto entity = registry.create("entity");
        registry.add<DynamicTag>(entity);
        scene.begin();
        registry.destroyKeepingChildren(entity);
        const auto before = registry.staticVersion();
        scene.update(0.0f);
        CHECK(registry.staticVersion() == before);
    }
}
