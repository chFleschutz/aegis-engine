#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.physics;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace
{
using namespace aegis;
using physics::BoxShape;
using physics::CapsuleShape;
using physics::CharacterController;
using physics::Collider;
using physics::ConvexShape;
using physics::MeshShape;
using physics::MotionType;
using physics::RigidBody;
using physics::SphereShape;

auto registerTypes(reflect::TypeRegistry& types) -> void
{
    REQUIRE(world::registerComponents(types).has_value());
    REQUIRE(physics::registerComponents(types).has_value());
}

auto saveText(world::Registry& registry, const reflect::TypeRegistry& types) -> std::string
{
    auto scene = serialize::saveScene(registry, types, 0x5e3a91c4d07b2f68);
    REQUIRE(scene.has_value());
    return serialize::writeScene(*scene).value();
}

auto load(const std::string& text, const reflect::TypeRegistry& types, world::Registry& registry) -> void
{
    auto scene = serialize::parseScene(text, types);
    REQUIRE(scene.has_value());
    REQUIRE(serialize::instantiate(registry, types, *scene).has_value());
}

auto named(world::Registry& registry, std::string_view name) -> world::Entity
{
    for (const auto entity : registry.view<Name>())
    {
        if (registry.get<Name>(world::Entity{ entity }).name == name)
            return world::Entity{ entity };
    }
    return {};
}
}

TEST_SUITE("physics::components")
{
    TEST_CASE("loads a saved RigidBody and Collider back the same, with its layer")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        world::Registry original;
        const auto crate = original.create("Crate", { 1.0f, 2.0f, 3.0f });
        original.add<RigidBody>(crate, RigidBody{
                                           .motionType = MotionType::Kinematic,
                                           .mass = 12.5f,
                                           .friction = 0.8f,
                                           .restitution = 0.25f,
                                           .linearDamping = 0.1f,
                                           .angularDamping = 0.2f,
                                           .gravityFactor = 0.5f,
                                           .initialVelocity = { 1.0f, -2.0f, 3.0f },
                                       });
        original.add<Collider>(crate, Collider{ .shape = BoxShape{ .halfExtents = { 0.5f, 1.0f, 1.5f } }, .offset = { 0.0f, 0.0f, 0.25f }, .layer = "Debris" });
        const auto pill = original.create("Pill");
        original.add<Collider>(pill, Collider{ .shape = CapsuleShape{ .radius = 0.3f, .halfHeight = 0.9f } });
        const auto ball = original.create("Ball");
        original.add<Collider>(ball, Collider{ .shape = SphereShape{ .radius = 2.0f }, .sensor = true });
        const std::string text = saveText(original, types);

        world::Registry loaded;
        load(text, types, loaded);
        CHECK(saveText(loaded, types) == text);

        const auto& body = loaded.get<RigidBody>(named(loaded, "Crate"));
        CHECK(body.motionType == MotionType::Kinematic);
        CHECK(body.mass == 12.5f);
        CHECK(body.friction == 0.8f);
        CHECK(body.restitution == 0.25f);
        CHECK(body.linearDamping == 0.1f);
        CHECK(body.angularDamping == 0.2f);
        CHECK(body.gravityFactor == 0.5f);
        CHECK(body.initialVelocity == math::Float3{ 1.0f, -2.0f, 3.0f });

        const auto& box = loaded.get<Collider>(named(loaded, "Crate"));
        REQUIRE(std::holds_alternative<BoxShape>(box.shape));
        CHECK(std::get<BoxShape>(box.shape).halfExtents == math::Float3{ 0.5f, 1.0f, 1.5f });
        CHECK(box.offset == math::Float3{ 0.0f, 0.0f, 0.25f });
        CHECK(box.layer == "Debris");

        const auto& capsule = loaded.get<Collider>(named(loaded, "Pill"));
        REQUIRE(std::holds_alternative<CapsuleShape>(capsule.shape));
        CHECK(std::get<CapsuleShape>(capsule.shape).radius == 0.3f);
        CHECK(std::get<CapsuleShape>(capsule.shape).halfHeight == 0.9f);

        const auto& sphere = loaded.get<Collider>(named(loaded, "Ball"));
        REQUIRE(std::holds_alternative<SphereShape>(sphere.shape));
        CHECK(std::get<SphereShape>(sphere.shape).radius == 2.0f);
        CHECK(sphere.sensor);
        CHECK(!box.sensor);
        CHECK(sphere.layer.empty());
    }

    TEST_CASE("saves only the fields of a Collider's shape")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        const assets::AssetId rock{ 0x0f1e2d3c4b5a6978 };
        struct Expected
        {
            physics::ColliderShape shape;
            std::vector<std::string_view> sizes;
        };
        const auto cases = std::to_array<Expected>({
            { BoxShape{ .halfExtents = { 0.5f, 1.0f, 1.5f } }, { "halfExtents" } },
            { SphereShape{ .radius = 2.0f }, { "radius" } },
            { CapsuleShape{ .radius = 0.3f, .halfHeight = 0.9f }, { "radius", "halfHeight" } },
            { MeshShape{ .mesh = assets::AssetRef<assets::CollisionMesh>{ rock } }, { "mesh" } },
            { ConvexShape{ .mesh = assets::AssetRef<assets::CollisionMesh>{ rock } }, { "mesh" } },
        });
        for (const auto& expected : cases)
        {
            world::Registry registry;
            registry.add<Collider>(registry.create("Shape"), Collider{ .shape = expected.shape });
            auto scene = serialize::saveScene(registry, types, 0x5e3a91c4d07b2f68);
            REQUIRE(scene.has_value());
            REQUIRE(scene->entities.size() == 1);
            const auto& components = scene->entities.front().components;
            const auto collider = std::ranges::find(components, std::string_view{ "Collider" }, [](const serialize::SceneComponent& component) { return std::string_view{ component.type->name }; });
            REQUIRE(collider != components.end());
            CAPTURE(collider->fields.find("shape")->text);
            for (const std::string_view size : { "halfExtents", "radius", "halfHeight", "mesh" })
            {
                CAPTURE(size);
                CHECK((collider->fields.find(size) != nullptr) == std::ranges::contains(expected.sizes, size));
            }
            for (const std::string_view always : { "shape", "offset", "sensor", "layer" })
                CHECK(collider->fields.find(always) != nullptr);
        }
    }

    TEST_CASE("loads a Collider saved with the fields of every shape as the same component")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        // Written before the sizes had conditions: each shape with the sizes of the others as well, as the Goal Zone in
        // gameplay.scene (a box) still is
        const assets::AssetRef<assets::CollisionMesh> rock{ assets::AssetId{ 0x0f1e2d3c4b5a6978 } };
        const auto shapes = std::to_array<physics::ColliderShape>({
            BoxShape{ .halfExtents = { 2.0f, 1.0f, 2.0f } },
            SphereShape{ .radius = 2.0f },
            CapsuleShape{ .radius = 0.3f, .halfHeight = 0.9f },
            MeshShape{ .mesh = rock },
            ConvexShape{ .mesh = rock },
        });
        const auto others = std::to_array<std::pair<std::string_view, std::string_view>>({
            { "halfExtents", "[3, 3, 3]" },
            { "radius", "0.7" },
            { "halfHeight", "0.6" },
            { "mesh", "null" },
        });
        for (const auto& shape : shapes)
        {
            world::Registry original;
            original.add<Collider>(original.create("Zone"), Collider{ .shape = shape, .sensor = true });
            const std::string saved = saveText(original, types);
            std::string text = saved;
            const auto at = text.find(R"("shape": )");
            REQUIRE(at != std::string::npos);
            const auto lineEnd = text.find('\n', at);
            CAPTURE(text.substr(at, lineEnd - at));
            for (const auto& [field, value] : others)
            {
                if (!text.contains(std::format(R"("{}":)", field)))
                    text.insert(lineEnd, std::format(R"( "{}": {},)", field, value));
            }
            for (const auto& [field, value] : others)
                CHECK(text.contains(std::format(R"("{}":)", field)));

            world::Registry loaded;
            load(text, types, loaded);
            const auto& collider = loaded.get<Collider>(named(loaded, "Zone"));
            CHECK(collider.shape.index() == shape.index());
            CHECK(collider.sensor);
            CHECK(saveText(loaded, types) == saved);
        }
    }

    TEST_CASE("switches a Collider's shape through its shape field")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        const auto* info = types.find<Collider>();
        REQUIRE(info != nullptr);

        Collider collider;
        CHECK(std::get<std::int64_t>(*info->get(&collider, "shape")) == static_cast<std::int64_t>(physics::ShapeType::Box));
        REQUIRE(info->setText(&collider, "shape", "Capsule").has_value());
        REQUIRE(std::holds_alternative<CapsuleShape>(collider.shape));
        REQUIRE(info->set(&collider, "radius", 0.25f).has_value());
        REQUIRE(info->set(&collider, "halfHeight", 0.75f).has_value());
        CHECK(std::get<CapsuleShape>(collider.shape).radius == 0.25f);
        CHECK(std::get<CapsuleShape>(collider.shape).halfHeight == 0.75f);

        // Setting the shape it has keeps its sizes.
        REQUIRE(info->setText(&collider, "shape", "Capsule").has_value());
        CHECK(std::get<CapsuleShape>(collider.shape).radius == 0.25f);
    }

    TEST_CASE("reads a field the shape lacks as that shape's default and ignores writes to it")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        const auto* info = types.find<Collider>();
        Collider collider{ .shape = BoxShape{ .halfExtents = math::Float3{ 2.0f } } };

        CHECK(std::get<float>(*info->get(&collider, "radius")) == SphereShape{}.radius);
        CHECK(std::get<float>(*info->get(&collider, "halfHeight")) == CapsuleShape{}.halfHeight);
        REQUIRE(info->set(&collider, "radius", 9.0f).has_value());
        REQUIRE(std::holds_alternative<BoxShape>(collider.shape));
        CHECK(std::get<BoxShape>(collider.shape).halfExtents == math::Float3{ 2.0f });
    }

    TEST_CASE("loads a saved mesh or convex Collider back the same, naming its collision mesh")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        const assets::AssetId level{ 0x1a2b3c4d5e6f7081 };
        const assets::AssetId rock{ 0x0f1e2d3c4b5a6978 };
        world::Registry original;
        original.add<Collider>(original.create("Level"), Collider{ .shape = MeshShape{ .mesh = assets::AssetRef<assets::CollisionMesh>{ level } } });
        original.add<Collider>(original.create("Rock"), Collider{ .shape = ConvexShape{ .mesh = assets::AssetRef<assets::CollisionMesh>{ rock } } });
        const std::string text = saveText(original, types);
        CHECK(text.contains(level.toString()));
        CHECK(text.contains(rock.toString()));

        world::Registry loaded;
        load(text, types, loaded);
        CHECK(saveText(loaded, types) == text);
        const auto& mesh = loaded.get<Collider>(named(loaded, "Level"));
        REQUIRE(std::holds_alternative<MeshShape>(mesh.shape));
        CHECK(std::get<MeshShape>(mesh.shape).mesh.id() == level);
        const auto& hull = loaded.get<Collider>(named(loaded, "Rock"));
        REQUIRE(std::holds_alternative<ConvexShape>(hull.shape));
        CHECK(std::get<ConvexShape>(hull.shape).mesh.id() == rock);
    }

    TEST_CASE("gives the mesh field of a mesh or convex Collider the slot the asset library loads")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        const auto* field = types.find<Collider>()->findField("mesh");
        REQUIRE(field != nullptr);
        CHECK(field->kind == reflect::FieldKind::AssetRef);
        CHECK(field->assetType == "CollisionMesh");
        CHECK(field->sourceType == "StaticMesh");
        REQUIRE(field->assetSlot.has_value());

        // What AssetLibrary::resolve does with a reference read from a scene file
        const assets::AssetId id{ 0x2233445566778899 };
        Collider collider;
        REQUIRE(types.find<Collider>()->setText(&collider, "shape", "Convex").has_value());
        REQUIRE(field->setter(&collider, std::uint64_t{ id.value }).has_value());
        CHECK_FALSE(field->assetSlot->hasSlot(&collider));
        const auto loadedMesh = std::make_shared<assets::CollisionMesh>();
        field->assetSlot->setSlot(&collider,
            std::make_shared<assets::AssetSlot<assets::CollisionMesh>>(assets::AssetSlot<assets::CollisionMesh>{ assets::AssetState::Ready, loadedMesh, {} }));
        const auto& mesh = std::get<ConvexShape>(collider.shape).mesh;
        CHECK(mesh.id() == id);
        CHECK(mesh.get() == loadedMesh.get());

        // A shape without a mesh reads none and ignores writes.
        Collider box;
        CHECK(std::get<std::uint64_t>(field->getter(&box)) == 0);
        REQUIRE(field->setter(&box, std::uint64_t{ id.value }).has_value());
        CHECK(std::holds_alternative<BoxShape>(box.shape));
        CHECK_FALSE(field->assetSlot->hasSlot(&box));
    }

    TEST_CASE("loads a saved CharacterController back the same, without its desired velocity and grounded flag")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        world::Registry original;
        const auto hero = original.create("Hero");
        original.add<CharacterController>(hero, CharacterController{
                                                    .radius = 0.4f,
                                                    .height = 2.0f,
                                                    .maxSlope = math::radians(35.0f),
                                                    .stepHeight = 0.25f,
                                                    .pushStrength = 250.0f,
                                                    .gravityFactor = 0.5f,
                                                    .layer = "Player",
                                                    .desiredVelocity = { 1.0f, 2.0f, 3.0f },
                                                    .grounded = true,
                                                });
        const std::string text = saveText(original, types);
        CHECK(text.find("desiredVelocity") == std::string::npos);
        CHECK(text.find("grounded") == std::string::npos);

        world::Registry loaded;
        load(text, types, loaded);
        CHECK(saveText(loaded, types) == text);
        const auto& controller = loaded.get<CharacterController>(named(loaded, "Hero"));
        CHECK(controller.radius == 0.4f);
        CHECK(controller.height == 2.0f);
        CHECK(controller.maxSlope == math::radians(35.0f));
        CHECK(controller.stepHeight == 0.25f);
        CHECK(controller.pushStrength == 250.0f);
        CHECK(controller.gravityFactor == 0.5f);
        CHECK(controller.layer == "Player");
        CHECK(controller.desiredVelocity == math::Float3{ 0.0f });
        CHECK_FALSE(controller.grounded);
    }

    TEST_CASE("shows a CharacterController's maxSlope as an angle, and turns the degrees of version 1 into radians")
    {
        reflect::TypeRegistry types;
        registerTypes(types);
        const auto* type = types.find<CharacterController>();
        REQUIRE(type);
        const auto* slope = type->findField("maxSlope");
        REQUIRE(slope);
        CHECK(slope->meta.widget == reflect::FieldWidget::Angle);
        CHECK(slope->meta.max == math::radians(90.0));
        CHECK(slope->meta.unit.empty());

        // A hero whose CharacterController, saved at 'version', has the fields 'fields'
        auto heroText = [](int version, std::string_view fields) {
            return std::format(R"({{ "type": "Scene", "id": "5e3a91c4d07b2f68", "version": 1, "types": {{ "CharacterController": {} }},
  "entities": [
    {{ "id": "0000000000000001", "name": "Hero", "children": [], "components": {{ "CharacterController": {{
      {} }} }} }} ] }})",
                version, fields);
        };
        auto maxSlope = [&](int version, std::string_view fields) {
            world::Registry registry;
            load(heroText(version, fields), types, registry);
            return registry.get<CharacterController>(named(registry, "Hero")).maxSlope;
        };
        CHECK(maxSlope(1, R"("maxSlope": 45)") == math::radians(45.0f));
        CHECK(maxSlope(1, R"("radius": 0.5)") == CharacterController{}.maxSlope); // Without it, the default of today
        CHECK(maxSlope(2, R"("maxSlope": 0.75)") == 0.75f);

        const auto wrong = serialize::parseScene(heroText(1, R"("maxSlope": "steep")"), types);
        REQUIRE_FALSE(wrong.has_value());
        const auto message = serialize::describe(wrong.error());
        CAPTURE(message);
        CHECK(message.contains("maxSlope"));
        CHECK(message.contains('4')); // Its line
    }
}
