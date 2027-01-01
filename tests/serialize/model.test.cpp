#include <doctest/doctest.h>

import std;
import aegis.animation;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::assets::AssetId;
using aegis::assets::AssetRef;
using aegis::assets::Model;
using aegis::assets::ModelGpuMesh;
using aegis::assets::ModelNode;
using aegis::assets::SubAssetKeys;
using aegis::reflect::TypeRegistry;
using aegis::serialize::ErrorCode;
using aegis::serialize::Scene;
using aegis::world::Entity;
using aegis::world::Registry;

constexpr std::uint64_t modelId = 0x00000000000000aa;

auto registerTypes(TypeRegistry& types) -> void
{
    REQUIRE(aegis::world::registerComponents(types).has_value());
}

// The types and the animation components a skinned model's scene needs
auto registerSkinnedTypes(TypeRegistry& types) -> void
{
    registerTypes(types);
    REQUIRE(aegis::animation::registerComponents(types).has_value());
}

// A mesh whose primitives draw the mesh and material IDs `primitives`
auto meshOf(std::string name, std::initializer_list<std::pair<std::uint64_t, std::uint64_t>> primitives) -> ModelGpuMesh
{
    ModelGpuMesh mesh{ .name = std::move(name), .primitives = {} };
    for (const auto& [meshId, materialId] : primitives)
    {
        mesh.primitives.push_back({
            .mesh = AssetRef<aegis::assets::StaticMesh>{ AssetId{ meshId } },
            .material = AssetRef<aegis::assets::Material>{ AssetId{ materialId } },
        });
    }
    return mesh;
}

// A skeleton of a model, with the ID 'id' and the nodes of its joints
auto skeletonOf(std::string name, std::uint64_t id, std::vector<std::uint32_t> jointNodes) -> aegis::assets::ModelGpuSkeleton
{
    return { .name = std::move(name), .skeleton = AssetRef<aegis::assets::Skeleton>{ AssetId{ id } }, .jointNodes = std::move(jointNodes) };
}

// A character: an Armature with the joints hip and head, a hat on the head (with a brim below it) and a body of two
// primitives skinned with the skeleton 'rig'
auto character() -> Model
{
    Model model{ .name = "Character" };
    model.meshes = { meshOf("Body", { { 0x10, 0x20 }, { 0x11, 0x21 } }) };
    model.nodes = {
        ModelNode{ .name = "Armature", .translation = { 0.0f, 0.0f, 1.0f } },
        ModelNode{ .name = "hip", .parent = 0, .joint = 0 },
        ModelNode{ .name = "head", .translation = { 0.0f, 0.0f, 0.5f }, .parent = 1, .joint = 0 },
        ModelNode{ .name = "Hat", .translation = { 0.0f, 0.0f, 0.25f }, .scale = { 2.0f, 2.0f, 2.0f }, .parent = 2 },
        ModelNode{ .name = "Brim", .parent = 3 },
        ModelNode{ .name = "Body", .mesh = 0, .parent = 0, .skeleton = 0 },
    };
    model.skeletons = { skeletonOf("rig", 0x50, { 1, 2 }) };
    return model;
}

// Two copies of the character's body that share its mesh, as an import of a file with one mesh skinned by two nodes
// makes it: the Armature with hip and head and the body skinned with 'rig', and Armature2 with hip2 and head2 and Body2
// skinned with 'rig2'
auto twoCopies() -> Model
{
    Model model{ .name = "Crowd" };
    model.meshes = { meshOf("Body", { { 0x10, 0x20 } }) };
    model.nodes = {
        ModelNode{ .name = "Armature" },
        ModelNode{ .name = "hip", .parent = 0, .joint = 0 },
        ModelNode{ .name = "head", .translation = { 0.0f, 0.0f, 0.5f }, .parent = 1, .joint = 0 },
        ModelNode{ .name = "Armature2", .translation = { 2.0f, 0.0f, 0.0f } },
        ModelNode{ .name = "hip2", .parent = 3, .joint = 1 },
        ModelNode{ .name = "head2", .translation = { 0.0f, 0.0f, 0.5f }, .parent = 4, .joint = 1 },
        ModelNode{ .name = "Body", .mesh = 0, .parent = 0, .skeleton = 0 },
        ModelNode{ .name = "Body2", .mesh = 0, .parent = 3, .skeleton = 1 },
    };
    model.skeletons = { skeletonOf("rig", 0x50, { 1, 2 }), skeletonOf("rig2", 0x51, { 4, 5 }) };
    return model;
}

// A ready skeleton with the ID 'id' and the joints 'hip<suffix>' and 'head<suffix>' 0.5 above it
auto readySkeleton(std::uint64_t id, std::string_view suffix) -> AssetRef<aegis::assets::Skeleton>
{
    auto skeleton = std::make_shared<aegis::assets::Skeleton>();
    skeleton->joints.push_back(aegis::assets::Joint{ .name = std::format("hip{}", suffix), .parent = std::nullopt });
    skeleton->joints.push_back(aegis::assets::Joint{ .name = std::format("head{}", suffix), .parent = 0u, .translation = { 0.0f, 0.0f, 0.5f } });
    return AssetRef<aegis::assets::Skeleton>::ready(AssetId{ id }, std::move(skeleton));
}

// The local IDs of the entities of 'scene' that have a component of the type 'type'
auto idsWith(const Scene& scene, std::string_view type) -> std::vector<std::uint64_t>
{
    std::vector<std::uint64_t> ids;
    for (const auto& entity : scene.entities)
    {
        if (std::ranges::any_of(entity.components, [&](const aegis::serialize::SceneComponent& c) { return std::string_view{ c.type->name } == type; }))
            ids.push_back(entity.id);
    }
    return ids;
}

// Entity IDs by key, numbered in the order modelScene asks for them, as a sidecar records them
class EntityIds
{
public:
    auto callback() -> aegis::serialize::ModelEntityId
    {
        return [this](const std::string& key) {
            const auto [it, inserted] = m_ids.try_emplace(key, m_ids.size() + 1);
            return it->second;
        };
    }

    auto at(const std::string& key) const -> std::uint64_t { return m_ids.at(key); }

    auto keys() const -> std::set<std::string>
    {
        std::set<std::string> keys;
        for (const auto& [key, id] : m_ids)
            keys.insert(key);
        return keys;
    }

private:
    std::map<std::string, std::uint64_t> m_ids;
};

auto modelScene(const Model& model, const TypeRegistry& types, EntityIds& ids, bool strictNames = false)
    -> std::expected<Scene, aegis::serialize::Error>
{
    aegis::assets::SubAssetKeys keys{ strictNames };
    return aegis::serialize::modelScene(model, modelId, types, ids.callback(), keys);
}

// The entities of `scene` in `registry`, with their local IDs
auto instantiated(Registry& registry, const TypeRegistry& types, const Scene& scene) -> void
{
    REQUIRE(aegis::serialize::instantiate(registry, types, scene).has_value());
}

// Exactly equal vectors or quaternions (the file's numbers read back exactly)
template<class T>
auto same(const T& a, const T& b) -> bool
{
    return a == b;
}

auto entity(Registry& registry, std::uint64_t id) -> Entity
{
    const Entity found = registry.find(aegis::StableId{ id });
    REQUIRE(found);
    return found;
}

auto childIds(Registry& registry, Entity parent) -> std::vector<std::uint64_t>
{
    std::vector<std::uint64_t> ids;
    for (Entity child = registry.get<aegis::Children>(parent).first; child; child = registry.get<aegis::Siblings>(child).next)
        ids.push_back(registry.get<aegis::StableId>(child).value);
    return ids;
}
}

TEST_SUITE("serialize::modelScene")
{
    TEST_CASE("gives the root the model's name and rotation and puts the nodes below it")
    {
        TypeRegistry types;
        registerTypes(types);
        const math::Quat upAxis = math::Quat::fromAxisAngle(math::Float3{ 1.0f, 0.0f, 0.0f }, math::radians(90.0f));
        Model model{ .name = "Helmet", .rootRotation = upAxis };
        model.nodes = {
            ModelNode{ .name = "Body", .translation = { 1.0f, 2.0f, 3.0f }, .scale = { 2.0f, 2.0f, 2.0f } },
            ModelNode{ .name = "Visor", .rotation = upAxis, .parent = 0 },
            ModelNode{ .name = "Stand" },
        };

        EntityIds ids;
        auto scene = modelScene(model, types, ids);
        REQUIRE(scene.has_value());
        CHECK(scene->id == modelId);
        CHECK(scene->entities.size() == 4);

        Registry registry;
        instantiated(registry, types, *scene);
        const Entity root = entity(registry, ids.at(std::string{ SubAssetKeys::rootEntity }));
        CHECK(registry.get<aegis::Name>(root).name == "Helmet");
        CHECK(same(registry.get<aegis::Transform>(root).rotation, upAxis));
        CHECK_FALSE(registry.get<aegis::Parent>(root).entity);
        CHECK(childIds(registry, root) == std::vector{ ids.at("Entity/Body"), ids.at("Entity/Stand") });

        const Entity body = entity(registry, ids.at("Entity/Body"));
        CHECK(registry.get<aegis::Name>(body).name == "Body");
        CHECK(same(registry.get<aegis::Transform>(body).location, math::Float3{ 1.0f, 2.0f, 3.0f }));
        CHECK(same(registry.get<aegis::Transform>(body).scale, math::Float3{ 2.0f, 2.0f, 2.0f }));
        CHECK(childIds(registry, body) == std::vector{ ids.at("Entity/Visor") });
        CHECK(same(registry.get<aegis::Transform>(entity(registry, ids.at("Entity/Visor"))).rotation, upAxis));
        CHECK_FALSE(registry.has<aegis::MeshRenderer>(body));
    }

    TEST_CASE("draws a mesh of one primitive on its node")
    {
        TypeRegistry types;
        registerTypes(types);
        Model model{ .name = "Model" };
        model.meshes = { meshOf("Body", { { 0x10, 0x20 } }) };
        model.nodes = { ModelNode{ .name = "Body", .mesh = 0 } };

        EntityIds ids;
        auto scene = modelScene(model, types, ids);
        REQUIRE(scene.has_value());
        CHECK(scene->entities.size() == 2);

        Registry registry;
        instantiated(registry, types, *scene);
        const auto& renderer = registry.get<aegis::MeshRenderer>(entity(registry, ids.at("Entity/Body")));
        CHECK(renderer.mesh.id() == AssetId{ 0x10 });
        CHECK(renderer.material.id() == AssetId{ 0x20 });
    }

    TEST_CASE("draws the primitives of a mesh on child entities of its node")
    {
        TypeRegistry types;
        registerTypes(types);
        Model model{ .name = "Model" };
        model.meshes = { meshOf("Body", { { 0x10, 0x20 }, { 0x11, 0x21 } }) };
        model.nodes = { ModelNode{ .name = "Body", .mesh = 0 }, ModelNode{ .name = "Visor", .parent = 0 } };

        EntityIds ids;
        auto scene = modelScene(model, types, ids);
        REQUIRE(scene.has_value());

        Registry registry;
        instantiated(registry, types, *scene);
        const Entity body = entity(registry, ids.at("Entity/Body"));
        CHECK_FALSE(registry.has<aegis::MeshRenderer>(body));
        CHECK(childIds(registry, body) == std::vector{ ids.at("Entity/Body/0"), ids.at("Entity/Body/1"), ids.at("Entity/Visor") });
        for (std::uint64_t sub = 0; sub < 2; ++sub)
        {
            const Entity primitive = entity(registry, ids.at(std::format("Entity/Body/{}", sub)));
            CHECK(registry.get<aegis::Name>(primitive).name == std::format("Body_Submesh_{}", sub));
            CHECK(registry.get<aegis::MeshRenderer>(primitive).mesh.id() == AssetId{ 0x10 + sub });
            CHECK(registry.get<aegis::MeshRenderer>(primitive).material.id() == AssetId{ 0x20 + sub });
        }
    }

    TEST_CASE("draws the root mesh of a model without nodes on the root")
    {
        TypeRegistry types;
        registerTypes(types);
        Model model{ .name = "cube", .rootMesh = 0 };
        model.meshes = { meshOf("cube", { { 0x10, 0x20 } }) };

        EntityIds ids;
        auto scene = modelScene(model, types, ids);
        REQUIRE(scene.has_value());
        REQUIRE(scene->entities.size() == 1);
        CHECK(ids.keys() == std::set<std::string>{ std::string{ SubAssetKeys::rootEntity } });

        Registry registry;
        instantiated(registry, types, *scene);
        CHECK(registry.get<aegis::MeshRenderer>(entity(registry, ids.at(std::string{ SubAssetKeys::rootEntity }))).mesh.id() == AssetId{ 0x10 });
    }

    TEST_CASE("keys entities by node name like sub-assets")
    {
        TypeRegistry types;
        registerTypes(types);
        Model model{ .name = "Model" };
        model.nodes = { ModelNode{ .name = "Wheel" }, ModelNode{ .name = "" }, ModelNode{ .name = "Wheel" }, ModelNode{ .name = "A/B" } };

        EntityIds ids;
        REQUIRE(modelScene(model, types, ids).has_value());
        CHECK(ids.keys() == std::set<std::string>{ "Entity/#root", "Entity/Wheel", "Entity/#1", "Entity/Wheel#1", "Entity/A\\/B" });
        for (const auto& key : ids.keys())
            CHECK(SubAssetKeys::isEntityKey(key));
    }

    TEST_CASE("gives the same scene for the same entity IDs")
    {
        TypeRegistry types;
        registerTypes(types);
        Model model{ .name = "Model" };
        model.meshes = { meshOf("Body", { { 0x10, 0x20 }, { 0x11, 0x21 } }) };
        model.nodes = { ModelNode{ .name = "Body", .mesh = 0 }, ModelNode{ .name = "Visor", .parent = 0 } };

        EntityIds first, second;
        auto a = modelScene(model, types, first);
        auto b = modelScene(model, types, second);
        REQUIRE(a.has_value());
        REQUIRE(b.has_value());
        CHECK(aegis::serialize::writeScene(*a).value() == aegis::serialize::writeScene(*b).value());

        // Its scene file reads back as the same scene
        auto read = aegis::serialize::parseScene(aegis::serialize::writeScene(*a).value(), types);
        REQUIRE(read.has_value());
        CHECK(aegis::serialize::writeScene(*read).value() == aegis::serialize::writeScene(*a).value());
    }

    TEST_CASE("fails on an unnamed node with strictNames")
    {
        TypeRegistry types;
        registerTypes(types);
        Model model{ .name = "Model" };
        model.nodes = { ModelNode{ .name = "" } };

        EntityIds ids;
        auto scene = modelScene(model, types, ids, true);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("fails without Transform and MeshRenderer registered")
    {
        TypeRegistry types;
        EntityIds ids;
        auto scene = modelScene(Model{ .name = "Model" }, types, ids);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::UnknownType);
    }

    TEST_CASE("a skinned model's scene has no joint entities, one Pose, renderers naming it and an attached prop")
    {
        TypeRegistry types;
        registerSkinnedTypes(types);
        EntityIds ids;
        auto scene = modelScene(character(), types, ids);
        REQUIRE(scene.has_value());
        CHECK_FALSE(ids.keys().contains("Entity/hip"));
        CHECK_FALSE(ids.keys().contains("Entity/head"));
        CHECK(scene->entities.size() == 7); // Root, Armature, Hat, Brim, Body and its two primitives

        // The Pose sits on the Armature, which parents the root joint; the Animator on the root
        const auto armatureId = ids.at("Entity/Armature");
        CHECK(idsWith(*scene, "Pose") == std::vector{ armatureId });
        CHECK(idsWith(*scene, "Animator") == std::vector{ ids.at(std::string{ SubAssetKeys::rootEntity }) });
        CHECK(idsWith(*scene, "MeshRenderer").empty());

        Registry registry;
        instantiated(registry, types, *scene);
        const Entity armature = entity(registry, armatureId);
        CHECK(registry.get<aegis::animation::Pose>(armature).skeleton.id() == AssetId{ 0x50 });
        CHECK(same(registry.get<aegis::Transform>(armature).location, math::Float3{ 0.0f, 0.0f, 1.0f }));
        const Entity root = entity(registry, ids.at(std::string{ SubAssetKeys::rootEntity }));
        CHECK(registry.get<aegis::animation::Animator>(root).clip.id() == AssetId{});

        for (std::uint64_t sub = 0; sub < 2; ++sub)
        {
            const Entity primitive = entity(registry, ids.at(std::format("Entity/Body/{}", sub)));
            const auto& renderer = registry.get<aegis::animation::SkinnedMeshRenderer>(primitive);
            CHECK(renderer.mesh.id() == AssetId{ 0x10 + sub });
            CHECK(renderer.material.id() == AssetId{ 0x20 + sub });
            CHECK(registry.find(renderer.pose) == armature);
        }

        // The hat follows the head from the Armature, at its own offset; the brim stays below the hat
        const Entity hat = entity(registry, ids.at("Entity/Hat"));
        CHECK(registry.get<aegis::Parent>(hat).entity == armature);
        const auto& attachment = registry.get<aegis::animation::JointAttachment>(hat);
        CHECK(attachment.joint == "head");
        CHECK(same(attachment.translation, math::Float3{ 0.0f, 0.0f, 0.25f }));
        CHECK(same(attachment.scale, math::Float3{ 2.0f, 2.0f, 2.0f }));
        CHECK(childIds(registry, hat) == std::vector{ ids.at("Entity/Brim") });
        CHECK_FALSE(registry.has<aegis::animation::JointAttachment>(entity(registry, ids.at("Entity/Brim"))));
        CHECK(childIds(registry, armature) == std::vector{ ids.at("Entity/Hat"), ids.at("Entity/Body") });
    }

    TEST_CASE("puts the Pose on the root when the root joints have no parent node")
    {
        TypeRegistry types;
        registerSkinnedTypes(types);
        Model model{ .name = "Model" };
        model.meshes = { meshOf("Body", { { 0x10, 0x20 } }) };
        model.nodes = { ModelNode{ .name = "hip", .joint = 0 }, ModelNode{ .name = "Body", .mesh = 0, .skeleton = 0 } };
        model.skeletons = { skeletonOf("rig", 0x50, { 0 }) };

        EntityIds ids;
        auto scene = modelScene(model, types, ids);
        REQUIRE(scene.has_value());
        const auto rootId = ids.at(std::string{ SubAssetKeys::rootEntity });
        CHECK(idsWith(*scene, "Pose") == std::vector{ rootId });

        Registry registry;
        instantiated(registry, types, *scene);
        const auto& renderer = registry.get<aegis::animation::SkinnedMeshRenderer>(entity(registry, ids.at("Entity/Body")));
        CHECK(renderer.pose.id.value == rootId);
    }

    TEST_CASE("gives each skeleton over one node a Pose entity of its own")
    {
        TypeRegistry types;
        registerSkinnedTypes(types);
        // A body and its clothes, each with a skin of the same joints
        Model model = character();
        model.meshes.push_back(meshOf("Clothes", { { 0x12, 0x22 } }));
        model.nodes.push_back(ModelNode{ .name = "Clothes", .mesh = 1, .parent = 0, .skeleton = 1 });
        model.skeletons.push_back(skeletonOf("cloth", 0x51, { 1, 2 }));

        EntityIds ids;
        auto scene = modelScene(model, types, ids);
        REQUIRE(scene.has_value());
        const auto rigId = ids.at("Entity/#pose/rig");
        const auto clothId = ids.at("Entity/#pose/cloth");
        CHECK(idsWith(*scene, "Pose") == std::vector{ rigId, clothId });
        for (const auto& key : ids.keys())
            CHECK(SubAssetKeys::isEntityKey(key));

        Registry registry;
        instantiated(registry, types, *scene);
        const Entity armature = entity(registry, ids.at("Entity/Armature"));
        CHECK_FALSE(registry.has<aegis::animation::Pose>(armature));
        const Entity rig = entity(registry, rigId);
        const Entity cloth = entity(registry, clothId);
        CHECK(registry.get<aegis::Name>(rig).name == "rig");
        CHECK(registry.get<aegis::Parent>(cloth).entity == armature);
        CHECK(registry.get<aegis::animation::Pose>(cloth).skeleton.id() == AssetId{ 0x51 });
        CHECK(registry.find(registry.get<aegis::animation::SkinnedMeshRenderer>(entity(registry, ids.at("Entity/Body/0"))).pose) == rig);
        CHECK(registry.find(registry.get<aegis::animation::SkinnedMeshRenderer>(entity(registry, ids.at("Entity/Clothes"))).pose) == cloth);
        // The hat follows the head of the first skeleton it is a joint of
        CHECK(registry.get<aegis::Parent>(entity(registry, ids.at("Entity/Hat"))).entity == rig);
    }

    TEST_CASE("draws each copy of a shared mesh with its own skin's Pose")
    {
        TypeRegistry types;
        registerSkinnedTypes(types);
        EntityIds ids;
        auto scene = modelScene(twoCopies(), types, ids);
        REQUIRE(scene.has_value());
        CHECK(idsWith(*scene, "Pose") == std::vector{ ids.at("Entity/Armature"), ids.at("Entity/Armature2") });

        Registry registry;
        instantiated(registry, types, *scene);
        const Entity armature = entity(registry, ids.at("Entity/Armature"));
        const Entity armature2 = entity(registry, ids.at("Entity/Armature2"));
        CHECK(registry.get<aegis::animation::Pose>(armature2).skeleton.id() == AssetId{ 0x51 });
        const auto& body = registry.get<aegis::animation::SkinnedMeshRenderer>(entity(registry, ids.at("Entity/Body")));
        const auto& body2 = registry.get<aegis::animation::SkinnedMeshRenderer>(entity(registry, ids.at("Entity/Body2")));
        CHECK(body2.mesh.id() == body.mesh.id());
        CHECK(registry.find(body.pose) == armature);
        CHECK(registry.find(body2.pose) == armature2);
    }

    TEST_CASE("an Animator that moves one copy of a shared mesh's joints leaves the other copy's Pose at its own values")
    {
        TypeRegistry types;
        registerSkinnedTypes(types);
        EntityIds ids;
        auto scene = modelScene(twoCopies(), types, ids);
        REQUIRE(scene.has_value());

        aegis::world::World world;
        world.addSystem<aegis::animation::AnimationSystem>();
        auto& registry = world.registry();
        instantiated(registry, types, *scene);
        const Entity armature = entity(registry, ids.at("Entity/Armature"));
        const Entity armature2 = entity(registry, ids.at("Entity/Armature2"));
        // The asset library's part: the scene names the skeletons by ID
        registry.get<aegis::animation::Pose>(armature).skeleton = readySkeleton(0x50, "");
        registry.get<aegis::animation::Pose>(armature2).skeleton = readySkeleton(0x51, "2");

        // hip walks from x = 0 to x = 2 over a second
        auto clip = std::make_shared<aegis::assets::AnimationClip>();
        clip->duration = 1.0f;
        clip->channels.push_back(aegis::assets::AnimationChannel{ .target = "hip", .property = aegis::assets::AnimationProperty::Translation, .interpolation = aegis::assets::AnimationInterpolation::Linear, .times = { 0.0f, 1.0f }, .vectors = { math::Float3{}, math::Float3{ 2.0f, 0.0f, 0.0f } }, .rotations = {} });
        registry.get<aegis::animation::Animator>(entity(registry, ids.at(std::string{ SubAssetKeys::rootEntity }))).clip = AssetRef<aegis::assets::AnimationClip>::ready(AssetId{ 0x60 }, std::move(clip));
        world.begin();
        world.update(0.5f, aegis::world::UpdateMode::Play);

        // The Poses each copy draws with
        const auto poseOf = [&](const std::string& key) -> const aegis::animation::Pose& {
            const Entity pose = registry.find(registry.get<aegis::animation::SkinnedMeshRenderer>(entity(registry, ids.at(key))).pose);
            REQUIRE(pose);
            return registry.get<aegis::animation::Pose>(pose);
        };
        const auto& pose = poseOf("Entity/Body");
        const auto& pose2 = poseOf("Entity/Body2");
        REQUIRE(pose.joints.size() == 2);
        REQUIRE(pose2.joints.size() == 2);
        CHECK(math::length(pose.joints[0].translation - math::Float3{ 1.0f, 0.0f, 0.0f }) < 1e-4f);
        CHECK(same(pose2.joints[0].translation, math::Float3{}));
        CHECK(same(pose2.joints[1].translation, math::Float3{ 0.0f, 0.0f, 0.5f }));
    }

    TEST_CASE("draws a joint's mesh from an entity attached to the joint")
    {
        TypeRegistry types;
        registerSkinnedTypes(types);
        Model model = character();
        model.meshes.push_back(meshOf("Visor", { { 0x13, 0x23 } }));
        model.nodes[2].mesh = 1;

        EntityIds ids;
        auto scene = modelScene(model, types, ids);
        REQUIRE(scene.has_value());

        Registry registry;
        instantiated(registry, types, *scene);
        const Entity head = entity(registry, ids.at("Entity/head"));
        CHECK(registry.get<aegis::Parent>(head).entity == entity(registry, ids.at("Entity/Armature")));
        CHECK(registry.get<aegis::animation::JointAttachment>(head).joint == "head");
        CHECK(same(registry.get<aegis::animation::JointAttachment>(head).translation, math::Float3{}));
        CHECK(registry.get<aegis::MeshRenderer>(head).mesh.id() == AssetId{ 0x13 });
    }

    TEST_CASE("fails for a skeleton whose root joints have different parents or a joint as parent")
    {
        TypeRegistry types;
        registerSkinnedTypes(types);
        EntityIds ids;

        Model split = character();
        split.nodes.push_back(ModelNode{ .name = "Other" });
        split.nodes.push_back(ModelNode{ .name = "tail", .parent = 6, .joint = 0 });
        split.skeletons[0].jointNodes.push_back(7);
        auto scene = modelScene(split, types, ids);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::InvalidData);

        // A second skin of the head alone, below the hip of the first
        Model nested = character();
        nested.skeletons.push_back(skeletonOf("face", 0x51, { 2 }));
        scene = modelScene(nested, types, ids);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("fails for a skinned model without the animation components registered")
    {
        TypeRegistry types;
        registerTypes(types);
        EntityIds ids;
        auto scene = modelScene(character(), types, ids);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::UnknownType);
    }

    TEST_CASE("fails when two entities get one ID")
    {
        TypeRegistry types;
        registerTypes(types);
        Model model{ .name = "Model" };
        model.nodes = { ModelNode{ .name = "A" } };

        aegis::assets::SubAssetKeys keys;
        auto scene = aegis::serialize::modelScene(model, modelId, types, [](const std::string&) { return std::uint64_t{ 7 }; }, keys);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::DuplicateEntity);
    }
}
