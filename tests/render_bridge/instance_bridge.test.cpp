#include <doctest/doctest.h>

import std;
import aegis.animation;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.render_bridge;
import aegis.render_passes.scene;
import aegis.world;

// Meshes and materials need a device, so these renderers draw nothing: the cases check what the bridge
// reports to the world, and that a renderer without a mesh or material never reaches the store.

TEST_SUITE("render_bridge::InstanceBridge")
{
    using aegis::InstanceBridge;
    using aegis::render_passes::InstanceStore;

    TEST_CASE("a mesh renderer without a mesh or material adds no instance")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);

        const auto entity = scene.create();
        scene.add<aegis::MeshRenderer>(entity);
        bridge.sync();
        scene.add<aegis::DynamicTag>(entity);
        bridge.sync();
        CHECK(store.instanceCount() == 0);

        scene.remove<aegis::DynamicTag>(entity);
        bridge.sync();
        CHECK(store.instanceCount() == 0);
    }

    TEST_CASE("mesh renderers that come and go leave the static version alone")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);
        const auto entity = scene.create();
        const auto version = scene.staticVersion();

        scene.add<aegis::MeshRenderer>(entity);
        scene.remove<aegis::MeshRenderer>(entity);
        scene.add<aegis::MeshRenderer>(entity);
        scene.destroy(entity);
        CHECK(scene.staticVersion() == version);
    }

    TEST_CASE("an entity that changes between static and dynamic leaves the static version alone")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);
        const auto entity = scene.create();
        const auto version = scene.staticVersion();

        scene.add<aegis::DynamicTag>(entity);
        scene.remove<aegis::DynamicTag>(entity);
        CHECK(scene.staticVersion() == version);
    }

    TEST_CASE("sync reads every static renderer after connect, then only the changed ones")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        for (int i = 0; i < 3; ++i)
            scene.add<aegis::MeshRenderer>(scene.create());
        bridge.connect(scene);

        bridge.sync();
        CHECK(bridge.staticReadCount() == 3);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 0);
    }

    TEST_CASE("sync reads a new renderer, a renderer tagged render-dirty and an entity that became static alone")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);
        for (int i = 0; i < 3; ++i)
            scene.add<aegis::MeshRenderer>(scene.create());
        bridge.sync();

        const auto added = scene.create();
        scene.add<aegis::MeshRenderer>(added);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 1);

        scene.add<aegis::RenderDirtyTag>(added);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 1);
        CHECK(!scene.has<aegis::RenderDirtyTag>(added));

        scene.add<aegis::DynamicTag>(added);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 0); // Read as a dynamic instance
        scene.remove<aegis::DynamicTag>(added);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 1);

        scene.destroy(added);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 0);
    }

    TEST_CASE("sync reads every static renderer again when the static version moved or the registry was cleared")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);
        for (int i = 0; i < 3; ++i)
            scene.add<aegis::MeshRenderer>(scene.create());
        bridge.sync();

        scene.invalidateStatic();
        bridge.sync();
        CHECK(bridge.staticReadCount() == 3);

        scene.clear();
        scene.add<aegis::MeshRenderer>(scene.create());
        bridge.sync();
        CHECK(bridge.staticReadCount() == 1);
    }

    TEST_CASE("sync after one static edit reads only the edited subtree")
    {
        aegis::world::World world;
        world.addSystem<aegis::world::TransformSystem>();
        auto& scene = world.registry();
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);

        const auto parent = scene.create("parent");
        const auto child = scene.create("child");
        REQUIRE(scene.setParent(child, parent));
        scene.add<aegis::MeshRenderer>(parent);
        scene.add<aegis::MeshRenderer>(child);
        std::vector<aegis::world::Entity> others;
        for (int i = 0; i < 4; ++i)
        {
            others.push_back(scene.create());
            scene.add<aegis::MeshRenderer>(others.back());
        }
        world.begin();
        world.update(0.0f);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 6);
        world.update(0.0f);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 0);

        scene.get<aegis::Transform>(parent).location.x = 2.0f;
        scene.markStaticDirty(parent);
        world.update(0.0f);
        CHECK(scene.has<aegis::RenderDirtyTag>(parent));
        CHECK(scene.has<aegis::RenderDirtyTag>(child));
        for (const auto other : others)
            CHECK(!scene.has<aegis::RenderDirtyTag>(other));
        bridge.sync();
        CHECK(bridge.staticReadCount() == 2);
        CHECK(!scene.has<aegis::RenderDirtyTag>(parent));
        CHECK(!scene.has<aegis::RenderDirtyTag>(child));
    }

    TEST_CASE("a new static renderer is marked for a transform update, a dynamic one is not")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);

        const auto fixed = scene.create();
        scene.remove<aegis::StaticDirtyTag>(fixed); // A new entity is marked
        scene.add<aegis::MeshRenderer>(fixed);
        CHECK(scene.has<aegis::StaticDirtyTag>(fixed));

        const auto moving = scene.create();
        scene.remove<aegis::StaticDirtyTag>(moving);
        scene.add<aegis::DynamicTag>(moving);
        scene.add<aegis::MeshRenderer>(moving);
        CHECK(!scene.has<aegis::StaticDirtyTag>(moving));
    }

    TEST_CASE("connecting empties the store")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        REQUIRE(store.add({}, { .materialTemplate = std::make_shared<const aegis::assets::MaterialTemplate>() }, false));

        InstanceBridge bridge{ store };
        bridge.connect(scene);
        bridge.connect(scene);
        CHECK(store.instanceCount() == 0);
        CHECK(store.batchCount() == 0);
    }

    TEST_CASE("a mesh renderer carries a RenderInstance while it exists")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        const auto before = scene.create();
        scene.add<aegis::MeshRenderer>(before);
        bridge.connect(scene);
        CHECK(scene.has<aegis::RenderInstance>(before));

        const auto after = scene.create();
        scene.add<aegis::MeshRenderer>(after);
        CHECK(scene.has<aegis::RenderInstance>(after));

        scene.remove<aegis::MeshRenderer>(after);
        CHECK(!scene.has<aegis::RenderInstance>(after));
    }

    TEST_CASE("disconnecting removes the RenderInstance components")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);
        const auto entity = scene.create();
        scene.add<aegis::MeshRenderer>(entity);

        bridge.disconnect();
        CHECK(!scene.has<aegis::RenderInstance>(entity));
        CHECK(store.instanceCount() == 0);
    }

    TEST_CASE("a skinned mesh renderer carries a SkinnedRenderInstance while it exists and until disconnect")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        const auto before = scene.create();
        scene.add<aegis::animation::SkinnedMeshRenderer>(before);
        bridge.connect(scene);
        CHECK(scene.has<aegis::SkinnedRenderInstance>(before));

        const auto after = scene.create();
        scene.add<aegis::animation::SkinnedMeshRenderer>(after);
        CHECK(scene.has<aegis::SkinnedRenderInstance>(after));
        scene.remove<aegis::animation::SkinnedMeshRenderer>(after);
        CHECK(!scene.has<aegis::SkinnedRenderInstance>(after));

        bridge.disconnect();
        CHECK(!scene.has<aegis::SkinnedRenderInstance>(before));
    }

    TEST_CASE("a skinned mesh renderer without a mesh, material or built pose adds no instance")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);

        // A Pose entity (with the GlobalTransform every entity has) whose pose was never built, as no AnimationSystem
        // ran, and a renderer naming it.
        const auto rig = scene.create();
        scene.add<aegis::animation::Pose>(rig);
        const auto body = scene.create();
        scene.add<aegis::animation::SkinnedMeshRenderer>(body).pose = aegis::EntityRef{ scene.get<aegis::StableId>(rig) };
        bridge.sync();
        CHECK(store.instanceCount() == 0);
        CHECK(!scene.get<aegis::SkinnedRenderInstance>(body).id);
    }

    TEST_CASE("a pose that mirrors a joint warns once naming it and a plain pose warns nothing")
    {
        std::vector<std::string> warnings;
        aegis::log::setSink([&](const aegis::log::Message& message) {
            if (message.level == aegis::log::Level::Warn)
                warnings.emplace_back(message.text);
        });

        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);

        // A Pose entity whose pose is built for a two-joint skeleton, as the AnimationSystem's update leaves it, and a
        // renderer naming it; with no mesh it draws nothing, but its pose is still checked.
        const auto posed = [&](std::string_view skeletonName, const aegis::math::Float3& wristScale) {
            auto skeleton = std::make_shared<aegis::assets::Skeleton>();
            skeleton->name = skeletonName;
            skeleton->joints = { { .name = "shoulder" }, { .name = "wrist", .parent = 0 } };
            const auto rig = scene.create();
            auto& pose = scene.add<aegis::animation::Pose>(rig);
            pose.builtFor = skeleton;
            pose.matrices = { aegis::math::Float4x4::identity(),
                aegis::math::transformMatrix(aegis::math::Float3{ 0.0f }, aegis::math::Quat::identity(), wristScale) };
            const auto body = scene.create();
            scene.add<aegis::animation::SkinnedMeshRenderer>(body).pose = aegis::EntityRef{ scene.get<aegis::StableId>(rig) };
        };
        posed("plain", aegis::math::Float3{ 1.0f, 1.0f, 1.0f });
        bridge.sync();
        CHECK(warnings.empty());

        posed("mirrored", aegis::math::Float3{ 1.0f, -1.0f, 1.0f });
        bridge.sync();
        bridge.sync();
        aegis::log::setSink({});
        REQUIRE(warnings.size() == 1);
        CHECK(warnings[0].contains("'mirrored'"));
        CHECK(warnings[0].contains("'wrist'"));
        CHECK(store.instanceCount() == 0);
    }

    TEST_CASE("a disconnected bridge no longer reports changes")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);
        bridge.disconnect();

        const auto entity = scene.create();
        scene.remove<aegis::StaticDirtyTag>(entity); // A new entity is marked
        scene.add<aegis::MeshRenderer>(entity);
        CHECK(!scene.has<aegis::RenderInstance>(entity));
        CHECK(!scene.has<aegis::StaticDirtyTag>(entity));
    }

    TEST_CASE("a static renderer whose mesh slot fills later is read again after the engine's resync")
    {
        aegis::world::Registry scene;
        InstanceStore store;
        InstanceBridge bridge{ store };
        bridge.connect(scene);
        aegis::AssetCache cache;
        constexpr aegis::assets::AssetId meshId{ 0x4d45 };

        const auto entity = scene.create();
        scene.add<aegis::MeshRenderer>(entity, aegis::MeshRenderer{ .mesh = cache.reserve<aegis::assets::StaticMesh>(meshId) });
        bridge.sync();
        bridge.sync();
        CHECK(bridge.staticReadCount() == 0); // Skipped while pending, and not read again on its own

        // The fill readies the slot; the engine invalidates the static set when takeReadied asks for a resync. A mesh
        // needs a device, so an empty one stands in and the renderer still draws nothing.
        (void)cache.fill<aegis::assets::StaticMesh>(meshId, nullptr);
        const auto readied = cache.takeReadied();
        REQUIRE(readied.size() == 1);
        CHECK(readied[0].assetType == aegis::assets::StaticMesh::assetType);
        bridge.sync();
        CHECK(bridge.staticReadCount() == 0);
        scene.invalidateStatic();
        bridge.sync();
        CHECK(bridge.staticReadCount() == 1);
    }
}
