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

// Meshes need a device, so most of these renderers draw nothing: the cases check what the bridge
// reports to the world, and that a renderer without a mesh or material never reaches the store. The ones that check
// what is stored draw standInMesh().

namespace
{
namespace math = aegis::math;

// A pointer to zeroed memory in place of a mesh, which needs a device to be created: the store reads only that it is
// there, its bounds and that it has no skin weights, and nothing destroys it as a mesh.
auto standInMesh() -> std::shared_ptr<aegis::assets::StaticMesh>
{
    using aegis::assets::StaticMesh;
    struct alignas(StaticMesh) Memory
    {
        std::array<std::byte, sizeof(StaticMesh)> bytes{};
    };
    const auto memory = std::make_shared<Memory>();
    return { memory, reinterpret_cast<StaticMesh*>(memory->bytes.data()) };
}

// A world with a main camera 3 m behind the origin and a bridge that follows it
struct BridgedWorld
{
    aegis::world::World world;
    aegis::render_passes::InstanceStore store;
    aegis::InstanceBridge bridge{ store };
    aegis::AssetCache cache;
    std::uint64_t lastId{ 0 }; // Of the cache's assets
    aegis::world::Entity camera;

    BridgedWorld()
    {
        world.addSystem<aegis::world::TransformSystem>();
        world.addSystem<aegis::world::CameraSystem>();
        bridge.connect(world.registry());
        camera = world.registry().create("Camera", { 0.0f, -3.0f, 0.0f });
        world.registry().add<aegis::Camera>(camera);
        world.setMainCamera(camera);
    }

    // The mesh renderer a mesh of its own and a material make
    auto renderer() -> aegis::MeshRenderer
    {
        using namespace aegis::assets;
        const AssetId mesh{ ++lastId };
        const AssetId material{ ++lastId };
        return {
            .mesh = cache.fill<StaticMesh>(mesh, standInMesh()),
            .material = cache.fill<Material>(material, Material::create(std::make_shared<const MaterialTemplate>())),
        };
    }

    auto update(aegis::world::UpdateMode mode = aegis::world::UpdateMode::Play) -> void
    {
        world.update(0.0f, mode);
        bridge.sync();
    }

    [[nodiscard]] auto drawn(aegis::world::Entity entity) -> math::Float3x4
    {
        return store.get(world.registry().get<aegis::RenderInstance>(entity).id.value()).model;
    }

    [[nodiscard]] auto dynamic(aegis::world::Entity entity) -> bool
    {
        return store.isDynamic(world.registry().get<aegis::RenderInstance>(entity).id.value());
    }

    [[nodiscard]] auto hasInstance(aegis::world::Entity entity) -> bool
    {
        return world.registry().get<aegis::RenderInstance>(entity).id.has_value();
    }

    auto setHidden(aegis::world::Entity entity, bool hidden) -> void
    {
        aegis::Entity{ world.registry(), entity }.setHidden(hidden);
    }

    // A renderer of a skinned mesh, with a Pose entity of its own
    auto addSkinned(aegis::world::Entity entity) -> void
    {
        auto& scene = world.registry();
        auto skeleton = std::make_shared<aegis::assets::Skeleton>();
        skeleton->joints = { { .name = "hand" } };
        const auto rig = scene.create("Rig");
        auto& pose = scene.add<aegis::animation::Pose>(rig);
        pose.builtFor = skeleton;
        pose.matrices = { math::Float4x4::identity() };
        const auto drawnWith = renderer();
        auto& skinned = scene.add<aegis::animation::SkinnedMeshRenderer>(entity);
        skinned.mesh = drawnWith.mesh;
        skinned.material = drawnWith.material;
        skinned.pose = aegis::EntityRef{ scene.get<aegis::StableId>(rig) };
    }

    // What the entity's instance is tinted with
    [[nodiscard]] auto tint(aegis::world::Entity entity) -> aegis::render_passes::InstanceTint
    {
        auto& scene = world.registry();
        const auto id = scene.has<aegis::SkinnedRenderInstance>(entity) ? scene.get<aegis::SkinnedRenderInstance>(entity).id
                                                                        : scene.get<aegis::RenderInstance>(entity).id;
        return store.get(id.value()).tint;
    }

    // The rows of the entity's own global transform
    [[nodiscard]] auto own(aegis::world::Entity entity) -> math::Float3x4
    {
        return aegis::render_passes::detail::toModelRows(world.registry().get<aegis::GlobalTransform>(entity).matrix);
    }

    // The rows of the entity's transform through its ViewModel
    [[nodiscard]] auto held(aegis::world::Entity entity) -> math::Float3x4
    {
        return aegis::render_passes::detail::toModelRows(aegis::viewModelTransform(world.registry(), entity).matrix);
    }
};
}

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
        scene.destroyKeepingChildren(entity);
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

        scene.destroyKeepingChildren(added);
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

    TEST_CASE("sync after a static entity moved reads only its subtree")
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

    TEST_CASE("a renderer below a ViewModel is dynamic and drawn through it in a world that began in Play")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto weapon = scene.create("Weapon", { 0.2f, -2.0f, 0.0f });
        const auto fixed = scene.create("Static part");
        const auto moving = scene.create("Dynamic part");
        const auto wall = scene.create("Wall");
        REQUIRE(scene.setParent(fixed, weapon));
        REQUIRE(scene.setParent(moving, weapon));
        scene.add<aegis::DynamicTag>(moving);
        scene.add<aegis::ViewModel>(weapon);
        for (const auto entity : { fixed, moving, wall })
            scene.add<aegis::MeshRenderer>(entity, bridged.renderer());

        bridged.world.begin();
        bridged.update();
        for (const auto entity : { fixed, moving })
        {
            CHECK(bridged.dynamic(entity));
            CHECK(bridged.drawn(entity) == bridged.held(entity));
            CHECK_FALSE(bridged.drawn(entity) == bridged.own(entity));
        }
        CHECK_FALSE(bridged.dynamic(wall));
        CHECK(bridged.drawn(wall) == bridged.own(wall));
        CHECK(bridged.bridge.staticReadCount() == 1);

        // It follows the camera, with no change of its own
        const auto before = bridged.drawn(fixed);
        scene.get<aegis::Transform>(bridged.camera).location.y = -4.0f;
        scene.markStaticDirty(bridged.camera);
        bridged.update();
        CHECK_FALSE(bridged.drawn(fixed) == before);
        CHECK(bridged.drawn(fixed) == bridged.held(fixed));

        // A play the editor paused keeps it applied
        bridged.update(aegis::world::UpdateMode::Edit);
        CHECK(bridged.drawn(fixed) == bridged.held(fixed));
        CHECK_FALSE(bridged.drawn(fixed) == bridged.own(fixed));
    }

    TEST_CASE("a renderer below a ViewModel is drawn where it is in a world that began in Edit")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto weapon = scene.create("Weapon", { 0.2f, -2.0f, 0.0f });
        scene.add<aegis::ViewModel>(weapon);
        scene.add<aegis::MeshRenderer>(weapon, bridged.renderer());

        bridged.world.begin(aegis::world::UpdateMode::Edit);
        bridged.update(aegis::world::UpdateMode::Edit);
        CHECK(bridged.drawn(weapon) == bridged.own(weapon));
        CHECK_FALSE(bridged.dynamic(weapon));
    }

    TEST_CASE("a world without a main camera draws a renderer below a ViewModel unchanged")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto weapon = scene.create("Weapon", { 0.2f, -2.0f, 0.0f });
        scene.add<aegis::ViewModel>(weapon);
        scene.add<aegis::MeshRenderer>(weapon, bridged.renderer());
        scene.destroyKeepingChildren(bridged.camera);

        bridged.world.begin();
        bridged.update();
        CHECK(bridged.drawn(weapon) == bridged.own(weapon));
    }

    TEST_CASE("removing a ViewModel, or taking a renderer from under it, puts the renderer back")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto weapon = scene.create("Weapon", { 0.2f, -2.0f, 0.0f });
        const auto part = scene.create("Part");
        const auto moving = scene.create("Dynamic part");
        const auto dropped = scene.create("Dropped part");
        for (const auto entity : { part, moving, dropped })
        {
            REQUIRE(scene.setParent(entity, weapon));
            scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        }
        scene.add<aegis::DynamicTag>(moving);
        bridged.world.begin();
        bridged.update();
        CHECK_FALSE(bridged.dynamic(part));

        // Added while the world runs
        scene.add<aegis::ViewModel>(weapon);
        bridged.update();
        for (const auto entity : { part, moving, dropped })
        {
            CHECK(bridged.dynamic(entity));
            CHECK_FALSE(bridged.drawn(entity) == bridged.own(entity));
        }

        REQUIRE(scene.removeParent(dropped));
        bridged.update();
        CHECK_FALSE(bridged.dynamic(dropped));
        CHECK(bridged.drawn(dropped) == bridged.own(dropped));
        CHECK(bridged.dynamic(part));

        scene.remove<aegis::ViewModel>(weapon);
        bridged.update();
        for (const auto entity : { part, moving })
            CHECK(bridged.drawn(entity) == bridged.own(entity));
        CHECK_FALSE(bridged.dynamic(part));
        CHECK(bridged.dynamic(moving));
        bridged.update();
        CHECK(bridged.bridge.staticReadCount() == 0);
    }

    TEST_CASE("a renderer below a ViewModel stays dynamic when its DynamicTag goes and when its renderer is replaced")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto weapon = scene.create("Weapon", { 0.2f, -2.0f, 0.0f });
        scene.add<aegis::ViewModel>(weapon);
        scene.add<aegis::DynamicTag>(weapon);
        scene.add<aegis::MeshRenderer>(weapon, bridged.renderer());
        bridged.world.begin();
        bridged.update();
        CHECK(bridged.dynamic(weapon));

        scene.remove<aegis::DynamicTag>(weapon);
        bridged.update();
        CHECK(bridged.dynamic(weapon));
        CHECK(bridged.drawn(weapon) == bridged.held(weapon));
        // The tag came and went between two syncs
        scene.add<aegis::DynamicTag>(weapon);
        scene.remove<aegis::DynamicTag>(weapon);
        bridged.update();
        CHECK(bridged.dynamic(weapon));

        scene.remove<aegis::MeshRenderer>(weapon);
        scene.add<aegis::MeshRenderer>(weapon, bridged.renderer());
        bridged.update();
        CHECK(bridged.store.instanceCount() == 1);
        CHECK(bridged.dynamic(weapon));
        CHECK(bridged.drawn(weapon) == bridged.held(weapon));

        scene.destroyKeepingChildren(weapon);
        bridged.update();
        CHECK(bridged.store.instanceCount() == 0);
    }

    TEST_CASE("a skinned renderer below a ViewModel is drawn at its Pose entity's transform through it")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        // The pose stands outside the ViewModel: the renderer's own parents decide
        auto skeleton = std::make_shared<aegis::assets::Skeleton>();
        skeleton->joints = { { .name = "hand" } };
        const auto rig = scene.create("Rig", { 0.2f, -2.0f, 0.0f });
        auto& pose = scene.add<aegis::animation::Pose>(rig);
        pose.builtFor = skeleton;
        pose.matrices = { math::Float4x4::identity() };
        const auto weapon = scene.create("Weapon", { 0.0f, 5.0f, 0.0f });
        const auto hands = scene.create("Hands");
        REQUIRE(scene.setParent(hands, weapon));
        scene.add<aegis::ViewModel>(weapon);
        const auto drawnWith = bridged.renderer();
        auto& renderer = scene.add<aegis::animation::SkinnedMeshRenderer>(hands);
        renderer.mesh = drawnWith.mesh;
        renderer.material = drawnWith.material;
        renderer.pose = aegis::EntityRef{ scene.get<aegis::StableId>(rig) };

        bridged.world.begin();
        bridged.update();
        const auto model = [&] { return bridged.store.get(scene.get<aegis::SkinnedRenderInstance>(hands).id.value()).model; };
        const auto through = aegis::viewModelTransform(scene, hands, scene.get<aegis::GlobalTransform>(rig));
        CHECK(model() == aegis::render_passes::detail::toModelRows(through.matrix));
        CHECK_FALSE(model() == bridged.own(rig));

        scene.remove<aegis::ViewModel>(weapon);
        bridged.update();
        CHECK(model() == bridged.own(rig));
    }

    TEST_CASE("a material or a mesh written to a static renderer is drawn from the next sync on without a tag")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto repainted = scene.create("Repainted", { 1.0f, 0.0f, 0.0f });
        const auto reshaped = scene.create("Reshaped", { 2.0f, 0.0f, 0.0f });
        const auto untouched = scene.create("Untouched", { 3.0f, 0.0f, 0.0f });
        for (const auto entity : { repainted, reshaped, untouched })
            scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        bridged.world.begin();
        bridged.update();
        bridged.update();
        REQUIRE(bridged.bridge.staticReadCount() == 0);

        const auto other = bridged.renderer();
        scene.get<aegis::MeshRenderer>(repainted).material = other.material;
        scene.get<aegis::MeshRenderer>(reshaped).mesh = other.mesh;
        bridged.update();
        CHECK(bridged.bridge.staticReadCount() == 2);
        for (const auto entity : { repainted, reshaped, untouched })
        {
            const auto& renderer = scene.get<aegis::MeshRenderer>(entity);
            const auto& drawn = bridged.store.get(scene.get<aegis::RenderInstance>(entity).id.value());
            CHECK(drawn.mesh.get() == renderer.mesh.get());
            CHECK(drawn.material.get() == renderer.material.get());
            CHECK(drawn.model == bridged.own(entity));
            CHECK_FALSE(bridged.dynamic(entity));
        }

        bridged.update();
        CHECK(bridged.bridge.staticReadCount() == 0);
    }

    TEST_CASE("a static renderer whose mesh or material is set to none loses its instance until it is set back")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto entity = scene.create();
        const auto original = bridged.renderer();
        scene.add<aegis::MeshRenderer>(entity, original);
        bridged.world.begin();
        bridged.update();
        REQUIRE(bridged.store.instanceCount() == 1);

        for (const auto& incomplete : { aegis::MeshRenderer{ .mesh = original.mesh }, aegis::MeshRenderer{ .material = original.material } })
        {
            scene.get<aegis::MeshRenderer>(entity) = incomplete;
            bridged.update();
            CHECK(bridged.store.instanceCount() == 0);
            CHECK_FALSE(scene.get<aegis::RenderInstance>(entity).id);
            CHECK(bridged.bridge.staticReadCount() == 1);
            bridged.update();
            CHECK(bridged.bridge.staticReadCount() == 0); // Not drawable and not drawn: unchanged

            scene.get<aegis::MeshRenderer>(entity) = original;
            bridged.update();
            CHECK(bridged.store.instanceCount() == 1);
            CHECK(scene.get<aegis::RenderInstance>(entity).id);
            CHECK(bridged.bridge.staticReadCount() == 1);
            bridged.update();
            CHECK(bridged.bridge.staticReadCount() == 0);
        }
    }

    TEST_CASE("a static renderer set to a material that is still loading is drawn with it once it has loaded")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto entity = scene.create();
        scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        bridged.world.begin();
        bridged.update();

        constexpr aegis::assets::AssetId pending{ 0x4d45 };
        scene.get<aegis::MeshRenderer>(entity).material = bridged.cache.reserve<aegis::assets::Material>(pending);
        bridged.update();
        CHECK(bridged.store.instanceCount() == 0);
        bridged.update();
        CHECK(bridged.bridge.staticReadCount() == 0);

        const auto loaded = aegis::assets::Material::create(std::make_shared<const aegis::assets::MaterialTemplate>());
        (void)bridged.cache.fill<aegis::assets::Material>(pending, loaded);
        bridged.update();
        REQUIRE(scene.get<aegis::RenderInstance>(entity).id);
        CHECK(bridged.store.get(*scene.get<aegis::RenderInstance>(entity).id).material.get() == loaded.get());
    }

    TEST_CASE("a material written to a renderer with a DynamicTag or below a ViewModel is drawn and no static read")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto weapon = scene.create("Weapon", { 0.2f, -2.0f, 0.0f });
        scene.add<aegis::ViewModel>(weapon);
        const auto moving = scene.create("Moving", { 1.0f, 0.0f, 0.0f });
        scene.add<aegis::DynamicTag>(moving);
        for (const auto entity : { weapon, moving })
            scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        bridged.world.begin();
        bridged.update();

        const auto material = bridged.renderer().material;
        for (const auto entity : { weapon, moving })
            scene.get<aegis::MeshRenderer>(entity).material = material;
        bridged.update();
        CHECK(bridged.bridge.staticReadCount() == 0);
        for (const auto entity : { weapon, moving })
            CHECK(bridged.store.get(scene.get<aegis::RenderInstance>(entity).id.value()).material.get() == material.get());
        CHECK(bridged.drawn(weapon) == bridged.held(weapon));
        CHECK(bridged.drawn(moving) == bridged.own(moving));
    }

    TEST_CASE("renderers on and below a hidden entity have no instance until it shows, static, dynamic and below a ViewModel")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto top = scene.create("Top", { 1.0f, 0.0f, 0.0f });
        const auto fixed = scene.create("Static");
        const auto moving = scene.create("Dynamic");
        const auto weapon = scene.create("Weapon");
        const auto held = scene.create("Held");
        const auto wall = scene.create("Wall");
        REQUIRE(scene.setParent(fixed, top));
        REQUIRE(scene.setParent(moving, fixed));
        REQUIRE(scene.setParent(weapon, top));
        REQUIRE(scene.setParent(held, weapon));
        scene.add<aegis::DynamicTag>(moving);
        scene.add<aegis::ViewModel>(weapon);
        for (const auto entity : { top, fixed, moving, held, wall })
            scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        bridged.world.begin();
        bridged.update();
        REQUIRE(bridged.store.instanceCount() == 5);

        for (int round = 0; round < 2; ++round)
        {
            CAPTURE(round);
            bridged.setHidden(top, true);
            bridged.setHidden(held, round == 1); // Hidden twice
            bridged.update();
            for (const auto entity : { top, fixed, moving, held })
                CHECK_FALSE(bridged.hasInstance(entity));
            CHECK(bridged.hasInstance(wall));
            CHECK(bridged.store.instanceCount() == 1);
            bridged.update();
            CHECK(bridged.store.instanceCount() == 1);
            CHECK(bridged.bridge.staticReadCount() == 0);

            bridged.setHidden(held, false);
            bridged.setHidden(top, false);
            bridged.update();
            CHECK(bridged.store.instanceCount() == 5);
            CHECK(bridged.bridge.staticReadCount() == 2);
            for (const auto entity : { top, fixed, moving })
                CHECK(bridged.drawn(entity) == bridged.own(entity));
            CHECK(bridged.drawn(held) == bridged.held(held));
            CHECK_FALSE(bridged.dynamic(top));
            CHECK_FALSE(bridged.dynamic(fixed));
            CHECK(bridged.dynamic(moving));
            CHECK(bridged.dynamic(held));
            bridged.update();
            CHECK(bridged.bridge.staticReadCount() == 0);
        }
    }

    TEST_CASE("a hidden renderer stays without an instance whatever happens to it, and shows as it is by then, without motion")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto weapon = scene.create("Weapon", { 0.2f, -2.0f, 0.0f });
        const auto part = scene.create("Part");
        const auto fixed = scene.create("Static", { 1.0f, 0.0f, 0.0f });
        const auto moving = scene.create("Dynamic", { 2.0f, 0.0f, 0.0f });
        REQUIRE(scene.setParent(part, weapon));
        scene.add<aegis::ViewModel>(weapon);
        scene.add<aegis::DynamicTag>(moving);
        for (const auto entity : { part, fixed, moving })
            scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        bridged.world.begin();
        bridged.update();
        for (const auto entity : { part, fixed, moving })
            bridged.setHidden(entity, true);
        bridged.update();
        REQUIRE(bridged.store.instanceCount() == 0);

        const auto stillHidden = [&] {
            bridged.update();
            return bridged.store.instanceCount() == 0;
        };
        for (const auto entity : { part, fixed, moving })
            scene.get<aegis::Transform>(entity).location.y += 1.0f;
        CHECK(stillHidden());
        const auto other = bridged.renderer();
        for (const auto entity : { part, fixed, moving })
            scene.get<aegis::MeshRenderer>(entity) = other;
        CHECK(stillHidden());
        scene.invalidateStatic();
        CHECK(stillHidden());
        scene.remove<aegis::MeshRenderer>(fixed);
        scene.add<aegis::MeshRenderer>(fixed, other);
        CHECK(stillHidden());
        scene.remove<aegis::DynamicTag>(moving);
        scene.remove<aegis::ViewModel>(weapon);
        CHECK(stillHidden());

        for (const auto entity : { part, fixed, moving })
            bridged.setHidden(entity, false);
        bridged.update();
        for (const auto entity : { part, fixed, moving })
        {
            const auto& instance = bridged.store.get(scene.get<aegis::RenderInstance>(entity).id.value());
            CHECK(instance.model == bridged.own(entity));
            CHECK(instance.previousModel == instance.model);
            CHECK(instance.mesh.get() == other.mesh.get());
            CHECK(instance.material.get() == other.material.get());
            CHECK_FALSE(bridged.dynamic(entity));
        }
    }

    TEST_CASE("an entity moved below a hidden one, or out from under it, changes with the next sync")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto hidden = scene.create("Hidden");
        const auto entity = scene.create("Moved");
        scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        bridged.setHidden(hidden, true);
        bridged.world.begin();
        bridged.update();
        CHECK(bridged.hasInstance(entity));
        REQUIRE(scene.setParent(entity, hidden));
        bridged.update();
        CHECK_FALSE(bridged.hasInstance(entity));
        REQUIRE(scene.removeParent(entity));
        bridged.update();
        CHECK(bridged.hasInstance(entity));

        REQUIRE(scene.setParent(entity, hidden));
        bridged.update();
        CHECK_FALSE(bridged.hasInstance(entity));
        scene.destroyKeepingChildren(hidden); // Its tag goes with it
        bridged.update();
        CHECK(bridged.hasInstance(entity));
    }

    TEST_CASE("a skinned renderer below a hidden entity has no instance in Play until it shows, whether or not its Pose entity is hidden")
    {
        using aegis::world::UpdateMode;
        for (const auto beganIn : { UpdateMode::Play, UpdateMode::Edit })
        {
            for (const std::string_view kind : { "static", "dynamic", "below a ViewModel" })
            {
                CAPTURE(static_cast<int>(beganIn));
                CAPTURE(kind);
                BridgedWorld bridged;
                auto& scene = bridged.world.registry();
                auto skeleton = std::make_shared<aegis::assets::Skeleton>();
                skeleton->joints = { { .name = "hand" } };
                const auto rig = scene.create("Rig", { 0.2f, -2.0f, 0.0f });
                auto& pose = scene.add<aegis::animation::Pose>(rig);
                pose.builtFor = skeleton;
                pose.matrices = { math::Float4x4::identity() };
                const auto body = scene.create("Body");
                const auto skin = scene.create("Skin");
                REQUIRE(scene.setParent(skin, body));
                if (kind == "dynamic")
                    scene.add<aegis::DynamicTag>(skin);
                if (kind == "below a ViewModel")
                    scene.add<aegis::ViewModel>(body);
                const auto drawnWith = bridged.renderer();
                auto& renderer = scene.add<aegis::animation::SkinnedMeshRenderer>(skin);
                renderer.mesh = drawnWith.mesh;
                renderer.material = drawnWith.material;
                renderer.pose = aegis::EntityRef{ scene.get<aegis::StableId>(rig) };
                bridged.world.begin(beganIn);
                bridged.update(beganIn);
                const auto shows = [&] { return scene.get<aegis::SkinnedRenderInstance>(skin).id.has_value(); };
                REQUIRE(shows());

                bridged.setHidden(body, true);
                for (int sync = 0; sync < 2; ++sync)
                {
                    bridged.update(beganIn);
                    CHECK(shows() == (beganIn == UpdateMode::Edit));
                    CHECK(bridged.store.instanceCount() == (beganIn == UpdateMode::Edit ? 1 : 0));
                }
                if (beganIn == UpdateMode::Edit)
                    continue;

                // Moved and posed anew meanwhile
                scene.get<aegis::Transform>(rig).location.x += 1.0f;
                scene.get<aegis::animation::Pose>(rig).matrices = { math::transformMatrix(math::Float3{ 1.0f }, math::Quat::identity(), math::Float3{ 1.0f }) };
                bridged.setHidden(body, false);
                bridged.update();
                REQUIRE(shows());
                const auto& instance = bridged.store.get(*scene.get<aegis::SkinnedRenderInstance>(skin).id);
                CHECK(instance.previousModel == instance.model);
                CHECK(instance.previousPalette == instance.palette);
                bridged.setHidden(rig, true); // The renderer stands outside it
                bridged.update();
                CHECK(shows());
            }
        }
    }

    TEST_CASE("a world that began in Edit draws its hidden renderers")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto hidden = scene.create("Hidden");
        const auto below = scene.create("Below it");
        const auto moving = scene.create("Dynamic");
        REQUIRE(scene.setParent(below, hidden));
        REQUIRE(scene.setParent(moving, hidden));
        scene.add<aegis::DynamicTag>(moving);
        scene.add<aegis::ViewModel>(below);
        for (const auto entity : { hidden, below, moving })
            scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        bridged.setHidden(hidden, true);
        bridged.world.begin(aegis::world::UpdateMode::Edit);
        bridged.update(aegis::world::UpdateMode::Edit);
        CHECK(bridged.store.instanceCount() == 3);
    }

    TEST_CASE("the nearest Tint at or above a renderer counts, alone")
    {
        for (const bool outerFirst : { true, false })
        {
            CAPTURE(outerFirst);
            BridgedWorld bridged;
            auto& scene = bridged.world.registry();
            const auto outside = scene.create("Outside");
            const auto top = scene.create("Top");
            const auto group = scene.create("Group"); // Draws nothing itself
            const auto fixed = scene.create("Static");
            const auto moving = scene.create("Dynamic");
            const auto skinned = scene.create("Skinned");
            const auto inner = scene.create("Inner");
            const auto below = scene.create("Below the inner");
            const auto plain = scene.create("Plain");
            for (const auto& [child, parent] : { std::pair{ top, outside }, std::pair{ group, top }, std::pair{ fixed, group }, std::pair{ moving, group },
                     std::pair{ skinned, moving }, std::pair{ inner, fixed }, std::pair{ below, inner }, std::pair{ plain, below } })
                REQUIRE(scene.setParent(child, parent));
            scene.add<aegis::DynamicTag>(moving);
            for (const auto entity : { outside, top, fixed, moving, inner, below, plain })
                scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
            bridged.addSkinned(skinned);
            const aegis::Tint red{ .color = { 1.0f, 0.0f, 0.0f }, .emissive = { 0.0f, 2.0f, 0.0f } };
            const aegis::Tint blue{ .color = { 0.0f, 0.0f, 1.0f } };
            // Whichever came first
            for (const auto& [entity, tint] : outerFirst ? std::array{ std::pair{ top, red }, std::pair{ inner, blue } }
                                                         : std::array{ std::pair{ inner, blue }, std::pair{ top, red } })
                scene.add<aegis::Tint>(entity, tint);
            scene.add<aegis::Tint>(plain); // Its own look, in spite of those above
            bridged.world.begin();
            bridged.update();

            const auto packed = [](const aegis::Tint& tint) { return aegis::render_passes::toInstanceTint(tint.color, tint.emissive); };
            for (const auto entity : { top, fixed, moving, skinned })
                CHECK(bridged.tint(entity) == packed(red));
            for (const auto entity : { inner, below })
                CHECK(bridged.tint(entity) == packed(blue));
            for (const auto entity : { outside, plain })
                CHECK(bridged.tint(entity) == aegis::render_passes::InstanceTint{});
        }
    }

    TEST_CASE("a Tint that is added, changed, moved or removed reaches every kind of renderer in the next sync, in Edit too")
    {
        using aegis::render_passes::InstanceTint;
        using aegis::world::UpdateMode;
        for (const auto mode : { UpdateMode::Play, UpdateMode::Edit })
        {
            CAPTURE(static_cast<int>(mode));
            BridgedWorld bridged;
            auto& scene = bridged.world.registry();
            const auto body = scene.create("Body");
            const auto other = scene.create("Other");
            const auto fixed = scene.create("Static");
            const auto moving = scene.create("Dynamic");
            const auto skinned = scene.create("Skinned");
            const auto weapon = scene.create("Weapon");
            const auto held = scene.create("Held");
            const auto wall = scene.create("Wall");
            const std::array parts{ fixed, moving, skinned, weapon };
            for (const auto part : parts)
                REQUIRE(scene.setParent(part, body));
            REQUIRE(scene.setParent(held, weapon));
            scene.add<aegis::DynamicTag>(moving);
            scene.add<aegis::ViewModel>(weapon);
            for (const auto entity : { fixed, moving, held, wall })
                scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
            bridged.addSkinned(skinned);
            bridged.world.begin(mode);

            // Syncs twice: every renderer below the body, and no other, has 'tint' after the first, which reads a static
            // one again if the tint changed, and the second updates nothing
            const auto statics = mode == UpdateMode::Play ? 1u : 2u; // In Edit the held one is static
            const auto expectTint = [&](const InstanceTint& tint, std::uint32_t staticReads) {
                bridged.update(mode);
                CHECK(bridged.bridge.staticReadCount() == staticReads);
                for (const auto entity : { fixed, moving, skinned, held })
                    CHECK(bridged.tint(entity) == tint);
                CHECK(bridged.tint(wall) == InstanceTint{});
                CHECK_FALSE(bridged.dynamic(fixed));
                CHECK(bridged.dynamic(moving));
                bridged.store.endFrame();
                bridged.store.endFrame();
                bridged.update(mode);
                CHECK(bridged.bridge.staticReadCount() == 0);
                CHECK(bridged.store.staticDirty().empty());
                CHECK(bridged.store.dynamicDirty().empty());
            };
            expectTint({}, statics + 1); // With the wall

            scene.add<aegis::Tint>(body, aegis::Tint{ .color = { 1.0f, 0.0f, 0.0f } });
            expectTint(aegis::render_passes::toInstanceTint({ 1.0f, 0.0f, 0.0f }, {}), statics);

            scene.get<aegis::Tint>(body).emissive = { 0.0f, 3.0f, 0.0f };
            expectTint(aegis::render_passes::toInstanceTint({ 1.0f, 0.0f, 0.0f }, { 0.0f, 3.0f, 0.0f }), statics);

            scene.remove<aegis::Tint>(body);
            expectTint({}, statics);

            // Moved below a tinted entity, and out from under it
            scene.add<aegis::Tint>(other, aegis::Tint{ .color = { 0.0f, 1.0f, 0.0f } });
            expectTint({}, 0);
            REQUIRE(scene.setParent(body, other));
            expectTint(aegis::render_passes::toInstanceTint({ 0.0f, 1.0f, 0.0f }, {}), statics);
            REQUIRE(scene.removeParent(body));
            expectTint({}, statics);

            // The tinted entity goes and leaves what was below it
            REQUIRE(scene.setParent(body, other));
            expectTint(aegis::render_passes::toInstanceTint({ 0.0f, 1.0f, 0.0f }, {}), statics);
            scene.destroyKeepingChildren(other);
            expectTint({}, statics);
        }
    }

    TEST_CASE("a static renderer keeps its tint when it gets another material, is hidden, or changes sets, and takes one set meanwhile")
    {
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        const auto entity = scene.create();
        scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        scene.add<aegis::Tint>(entity, aegis::Tint{ .color = { 0.0f, 1.0f, 0.0f } });
        const auto current = [&] {
            const auto& tint = scene.get<aegis::Tint>(entity);
            return aegis::render_passes::toInstanceTint(tint.color, tint.emissive);
        };
        bridged.world.begin();
        bridged.update();
        CHECK(bridged.tint(entity) == current());

        scene.get<aegis::MeshRenderer>(entity).material = bridged.renderer().material;
        bridged.update();
        CHECK(bridged.tint(entity) == current());

        scene.add<aegis::DynamicTag>(entity);
        bridged.update();
        CHECK(bridged.tint(entity) == current());
        scene.remove<aegis::DynamicTag>(entity);
        bridged.update();
        CHECK(bridged.tint(entity) == current());

        bridged.setHidden(entity, true);
        bridged.update();
        scene.get<aegis::Tint>(entity).color = { 0.0f, 0.0f, 1.0f };
        bridged.update();
        CHECK(bridged.bridge.staticReadCount() == 0);
        bridged.setHidden(entity, false);
        bridged.update();
        CHECK(bridged.tint(entity) == current());

        scene.remove<aegis::MeshRenderer>(entity);
        bridged.update();
        scene.add<aegis::MeshRenderer>(entity, bridged.renderer());
        bridged.update();
        CHECK(bridged.tint(entity) == current());
    }

    TEST_CASE("a static renderer the store has no draw batch left for is drawn once one is free")
    {
        aegis::log::setSink([](const aegis::log::Message&) {}); // The bridge warns of the limit
        BridgedWorld bridged;
        auto& scene = bridged.world.registry();
        std::vector<aegis::world::Entity> entities;
        for (std::uint32_t i = 0; i <= InstanceStore::maxDrawBatches; ++i)
        {
            entities.push_back(scene.create());
            scene.add<aegis::MeshRenderer>(entities.back(), bridged.renderer()); // Each with a template of its own
        }
        bridged.world.begin();
        bridged.update();
        aegis::log::setSink({});
        const auto hasInstance = [&](aegis::world::Entity entity) { return scene.get<aegis::RenderInstance>(entity).id.has_value(); };
        REQUIRE(std::ranges::count_if(entities, hasInstance) == InstanceStore::maxDrawBatches);

        scene.get<aegis::MeshRenderer>(*std::ranges::find_if(entities, hasInstance)).mesh = {};
        bridged.update();
        bridged.update(); // The other may be compared before the batch is freed
        CHECK(bridged.store.instanceCount() == InstanceStore::maxDrawBatches);
    }

    TEST_CASE("sync hands the store the materials of the decals, each once, and no instance")
    {
        BridgedWorld bridged;
        auto& registry = bridged.world.registry();
        const auto first = bridged.renderer().material;
        const auto second = bridged.renderer().material;
        const auto hole = registry.create("Hole");
        registry.add<aegis::Decal>(hole, aegis::Decal{ .material = first });
        registry.add<aegis::Decal>(registry.create("Same"), aegis::Decal{ .material = first });
        const auto stain = registry.create("Stain");
        registry.add<aegis::Decal>(stain, aegis::Decal{ .material = second });
        registry.add<aegis::Decal>(registry.create("None"));

        bridged.update();
        CHECK(bridged.store.heldMaterials().size() == 2);
        CHECK(bridged.store.materials().empty());
        CHECK(bridged.store.instanceCount() == 0);

        registry.remove<aegis::Decal>(stain);
        bridged.update();
        REQUIRE(bridged.store.heldMaterials().size() == 1);
        CHECK(bridged.store.heldMaterials()[0].get() == first.get());

        bridged.bridge.disconnect();
        CHECK(bridged.store.heldMaterials().empty());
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
        CHECK(bridge.staticReadCount() == 0); // Skipped while pending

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
