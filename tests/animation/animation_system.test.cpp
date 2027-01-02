#include <doctest/doctest.h>

import std;
import aegis.animation;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.world;
import test_support;

namespace
{
using namespace aegis;
using animation::AnimationLayer;
using animation::AnimationSystem;
using animation::Animator;
using animation::ClipPoint;
using animation::Pose;
using assets::AnimationChannel;
using assets::AnimationClip;
using assets::AnimationInterpolation;
using assets::AnimationProperty;

auto near(const math::Float3& a, const math::Float3& b, float tolerance = 1e-4f) -> bool
{
    return math::length(a - b) <= tolerance;
}

auto near(const math::Quat& a, const math::Quat& b, float tolerance = 1e-4f) -> bool
{
    return std::abs(std::abs(math::dot(a, b)) - 1.0f) <= tolerance;
}

auto near(const math::Float4x4& a, const math::Float4x4& b, float tolerance = 1e-4f) -> bool
{
    for (std::size_t row = 0; row < 4; ++row)
    {
        for (std::size_t column = 0; column < 4; ++column)
        {
            if (std::abs(a[row, column] - b[row, column]) > tolerance)
                return false;
        }
    }
    return true;
}

auto aroundZ(float degrees) -> math::Quat
{
    return math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, math::radians(degrees));
}

// A skeleton of two joints: 'hip' at (0, 0, 1) and 'spine' 0.5 above it
auto makeSkeleton(std::uint64_t id = 1, std::vector<assets::Socket> sockets = {}) -> assets::AssetRef<assets::Skeleton>
{
    auto skeleton = std::make_shared<assets::Skeleton>();
    skeleton->name = "Rig";
    skeleton->joints.push_back(assets::Joint{ .name = "hip", .parent = std::nullopt, .translation = { 0.0f, 0.0f, 1.0f } });
    skeleton->joints.push_back(assets::Joint{ .name = "spine", .parent = 0u, .translation = { 0.0f, 0.0f, 0.5f } });
    skeleton->sockets = std::move(sockets);
    return assets::AssetRef<assets::Skeleton>::ready(assets::AssetId{ id }, std::move(skeleton));
}

// A skeleton of a body: 'hip', and below it 'leg' and 'spine', which has 'head' below it
auto makeBody(std::uint64_t id = 3) -> assets::AssetRef<assets::Skeleton>
{
    auto skeleton = std::make_shared<assets::Skeleton>();
    skeleton->name = "Body";
    skeleton->joints.push_back(assets::Joint{ .name = "hip", .parent = std::nullopt });
    skeleton->joints.push_back(assets::Joint{ .name = "leg", .parent = 0u });
    skeleton->joints.push_back(assets::Joint{ .name = "spine", .parent = 0u });
    skeleton->joints.push_back(assets::Joint{ .name = "head", .parent = 2u });
    return assets::AssetRef<assets::Skeleton>::ready(assets::AssetId{ id }, std::move(skeleton));
}

// The parent offset of makeOffsetSkeleton's 'tip': a non-joint node between it and 'upper' that moves by 1 along x and
// turns by 90 degrees about z
auto helperOffset() -> math::Float4x4
{
    return math::transformMatrix(math::Float3{ 1.0f, 0.0f, 0.0f }, math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, math::radians(90.0f)), math::Float3{ 1.0f });
}

// A skeleton still loading: its slot stays Pending until loadSkeleton fills it with makeSkeleton's
auto pendingSkeleton(std::uint64_t id) -> assets::AssetRef<assets::Skeleton>
{
    return assets::AssetRef<assets::Skeleton>{ assets::AssetId{ id }, std::make_shared<assets::AssetSlot<assets::Skeleton>>() };
}

void loadSkeleton(const assets::AssetRef<assets::Skeleton>& pending)
{
    pending.slot()->value = makeSkeleton().shared();
    pending.slot()->state = assets::AssetState::Ready;
}

// A skeleton of two joints: 'upper' at (0, 0, 1) and 'tip' 0.5 above it in the space of the node between them
auto makeOffsetSkeleton() -> assets::AssetRef<assets::Skeleton>
{
    auto skeleton = std::make_shared<assets::Skeleton>();
    skeleton->name = "Arm";
    skeleton->joints.push_back(assets::Joint{ .name = "upper", .parent = std::nullopt, .translation = { 0.0f, 0.0f, 1.0f } });
    skeleton->joints.push_back(assets::Joint{ .name = "tip", .parent = 0u, .translation = { 0.0f, 0.0f, 0.5f }, .parentOffset = helperOffset() });
    return assets::AssetRef<assets::Skeleton>::ready(assets::AssetId{ 2 }, std::move(skeleton));
}

auto translation(std::string target, math::Float3 from, math::Float3 to, float seconds = 1.0f) -> AnimationChannel
{
    return AnimationChannel{ .target = std::move(target), .property = AnimationProperty::Translation, .interpolation = AnimationInterpolation::Linear, .times = { 0.0f, seconds }, .vectors = { from, to }, .rotations = {} };
}

auto rotation(std::string target, math::Quat from, math::Quat to, float seconds = 1.0f) -> AnimationChannel
{
    return AnimationChannel{ .target = std::move(target), .property = AnimationProperty::Rotation, .interpolation = AnimationInterpolation::Linear, .times = { 0.0f, seconds }, .vectors = {}, .rotations = { from, to } };
}

auto makeClip(std::vector<AnimationChannel> channels, std::uint64_t id = 100) -> assets::AssetRef<AnimationClip>
{
    auto clip = std::make_shared<AnimationClip>();
    clip->name = "Clip" + std::to_string(id);
    for (const auto& channel : channels)
        clip->duration = std::max(clip->duration, channel.times.back());
    clip->channels = std::move(channels);
    return assets::AssetRef<AnimationClip>::ready(assets::AssetId{ id }, std::move(clip));
}

// A clip still loading: its slot stays Pending until load fills it, as the AssetLibrary does
auto pendingClip(std::uint64_t id) -> assets::AssetRef<AnimationClip>
{
    return assets::AssetRef<AnimationClip>{ assets::AssetId{ id }, std::make_shared<assets::AssetSlot<AnimationClip>>() };
}

// Fills a pendingClip's slot with a clip of these channels
void load(const assets::AssetRef<AnimationClip>& pending, std::vector<AnimationChannel> channels)
{
    pending.slot()->value = makeClip(std::move(channels)).shared();
    pending.slot()->state = assets::AssetState::Ready;
}

// The hip walks from x = 0 to x = 2 and the spine turns by 90 degrees over a second; the prop rises by 1
auto walkClip() -> assets::AssetRef<AnimationClip>
{
    return makeClip({
        translation("hip", { 0.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 1.0f }),
        rotation("spine", aroundZ(0.0f), aroundZ(90.0f)),
        translation("prop", { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }),
    });
}

// A walk of 1 s, whose hip goes from x = 0 to 1, and a run of 2 s, whose hip goes from x = 10 to 14: at the same share s
// of their length, half-way between the two the hip is at 5 + 2.5 s
auto slowWalk() -> assets::AssetRef<AnimationClip>
{
    return makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) }, 110);
}

auto longRunChannels() -> std::vector<AnimationChannel>
{
    return { translation("hip", { 10.0f, 0.0f, 1.0f }, { 14.0f, 0.0f, 1.0f }, 2.0f) };
}

auto longRun() -> assets::AssetRef<AnimationClip>
{
    return makeClip(longRunChannels(), 111);
}

// A clip that holds each of these joints at x for 'seconds'
auto holdAt(float x, std::vector<std::string> joints, std::uint64_t id, float seconds = 1.0f) -> assets::AssetRef<AnimationClip>
{
    std::vector<AnimationChannel> channels;
    for (auto& joint : joints)
        channels.push_back(translation(std::move(joint), { x, 0.0f, 0.0f }, { x, 0.0f, 0.0f }, seconds));
    return makeClip(std::move(channels), id);
}

struct Fixture
{
    world::World world;

    Fixture() { world.addSystem<AnimationSystem>(); }

    auto registry() -> world::Registry& { return world.registry(); }

    // A character: an Animator on the root, a Pose on the root and a named child 'prop'
    auto addCharacter(assets::AssetRef<AnimationClip> clip, bool loop = true) -> world::Entity
    {
        const auto root = registry().create("Character");
        registry().add<Pose>(root, Pose{ .skeleton = makeSkeleton() });
        registry().add<Animator>(root, Animator{ .clip = std::move(clip), .loop = loop });
        const auto prop = registry().create("prop");
        REQUIRE(registry().setParent(prop, root));
        return root;
    }

    auto child(world::Entity parent, std::string_view name) -> world::Entity
    {
        for (auto entity = registry().get<Children>(parent).first; entity; entity = registry().get<Siblings>(entity).next)
        {
            if (registry().get<Name>(entity).name == name)
                return entity;
        }
        return {};
    }

    void run(int frames, float seconds, world::UpdateMode mode = world::UpdateMode::Play)
    {
        for (int frame = 0; frame < frames; ++frame)
            world.update(seconds, mode);
    }

    // A character whose Animator plays the two clips in step
    auto addBlend(assets::AssetRef<AnimationClip> clip, assets::AssetRef<AnimationClip> blendClip, float blend, bool loop = true) -> world::Entity
    {
        const auto root = addCharacter(std::move(clip), loop);
        auto& animator = registry().get<Animator>(root);
        animator.blendClip = std::move(blendClip);
        animator.blend = blend;
        return root;
    }

    // A character of makeBody's joints whose Animator moves every joint from x = 0 to 1 over a second, looping
    auto addBody(std::string_view name = "Body") -> world::Entity
    {
        std::vector<AnimationChannel> channels;
        for (const auto* joint : { "hip", "leg", "spine", "head" })
            channels.push_back(translation(joint, { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }));
        const auto root = registry().create(std::string{ name });
        registry().add<Pose>(root, Pose{ .skeleton = makeBody() });
        registry().add<Animator>(root, Animator{ .clip = makeClip(std::move(channels), 120) });
        return root;
    }

    // Such a character that stands at x = 0, with a layer on its spine
    auto addLayered(AnimationLayer layer) -> world::Entity
    {
        const auto root = addBody();
        registry().get<Animator>(root).clip = holdAt(0.0f, { "hip", "leg", "spine", "head" }, 121);
        layer.joint = "spine";
        registry().add<AnimationLayer>(root, std::move(layer));
        return root;
    }

    auto layer(world::Entity entity) -> AnimationLayer& { return registry().get<AnimationLayer>(entity); }

    // Where the spine of a makeBody character is along x
    auto spineX(world::Entity entity) -> float { return joint(entity, 2).location.x; }

    // Where the hip of a character is along x
    auto hipX(world::Entity entity) -> float { return joint(entity, 0).location.x; }

    auto joint(world::Entity entity, std::size_t index) -> const animation::JointTransform& { return registry().get<Pose>(entity).joints.at(index); }

    struct Instance
    {
        world::Entity holder;
        world::Entity pose;
    };

    // A model's scene instance below 'parent' (none: a root), shaped as serialize::modelScene makes it: a moved, turned
    // and scaled holder 'name' whose child, the model's root entity, turns by 90 degrees about x and holds the Pose
    // entity '<name> pose', raised by 2
    auto addInstance(std::string_view name, assets::AssetRef<assets::Skeleton> skeleton = makeSkeleton(), world::Entity parent = {}) -> Instance
    {
        const auto holder = registry().create(std::string{ name });
        registry().get<Transform>(holder) = Transform{ .location = { 3.0f, 0.0f, 0.0f }, .rotation = aroundZ(90.0f), .scale = math::Float3{ 0.5f } };
        if (parent)
            REQUIRE(registry().setParent(holder, parent));
        const auto model = registry().create("#root");
        registry().get<Transform>(model).rotation = math::Quat::fromAxisAngle(math::Float3{ 1.0f, 0.0f, 0.0f }, math::radians(90.0f));
        REQUIRE(registry().setParent(model, holder));
        const auto pose = registry().create(std::format("{} pose", name));
        registry().get<Transform>(pose).location = { 0.0f, 0.0f, 2.0f };
        registry().add<Pose>(pose, Pose{ .skeleton = std::move(skeleton) });
        REQUIRE(registry().setParent(pose, model));
        return { .holder = holder, .pose = pose };
    }

    // An entity 'name' below 'parent' that follows the joint
    auto addAttachment(world::Entity parent, std::string_view name, std::string joint) -> world::Entity
    {
        const auto entity = registry().create(std::string{ name });
        REQUIRE(registry().setParent(entity, parent));
        registry().add<animation::JointAttachment>(entity, animation::JointAttachment{ .joint = std::move(joint) });
        return entity;
    }

    // The matrix of the Pose's joint in the world, from the Transforms above the Pose entity
    auto jointInWorld(world::Entity pose, std::size_t joint) -> math::Float4x4 { return world::globalFromTransforms(registry(), pose).matrix * registry().get<Pose>(pose).matrices.at(joint); }
};

using test_support::LogCapture;

// Saves 'from' as a save game file, reads it back and restores it into 'to', which has no entities yet. 'clips' and
// 'skeletons' stand in for the asset library: a restored reference holds only its ID and gets the ready one with that ID.
void saveAndRestore(world::World& from, world::World& to, std::span<const assets::AssetRef<AnimationClip>> clips, std::span<const assets::AssetRef<assets::Skeleton>> skeletons)
{
    reflect::TypeRegistry types;
    REQUIRE(world::registerComponents(types).has_value());
    REQUIRE(animation::registerComponents(types).has_value());
    auto saveGame = serialize::snapshot(from, types);
    REQUIRE(saveGame.has_value());
    auto parsed = serialize::parseSaveGame(serialize::writeSaveGame(*saveGame).value(), types);
    REQUIRE(parsed.has_value());

    const auto resolve = [](auto& ref, const auto& loaded) {
        const auto found = std::ranges::find(loaded, ref.id(), [](const auto& asset) { return asset.id(); });
        // CHECK, not REQUIRE: the hook runs inside restore, which a thrown REQUIRE would unwind
        CHECK(found != std::ranges::end(loaded));
        if (found != std::ranges::end(loaded))
            ref = *found;
    };
    const auto prepare = [&](const reflect::TypeInfo& type, void* component) {
        if (type.type == typeid(Animator))
        {
            resolve(static_cast<Animator*>(component)->clip, clips);
            if (auto& blendClip = static_cast<Animator*>(component)->blendClip; blendClip.id().valid())
                resolve(blendClip, clips);
        }
        else if (type.type == typeid(AnimationLayer))
            resolve(static_cast<AnimationLayer*>(component)->clip, clips);
        else if (type.type == typeid(Pose))
            resolve(static_cast<Pose*>(component)->skeleton, skeletons);
    };
    REQUIRE(serialize::restore(to, types, *parsed, prepare).has_value());
}
}

TEST_SUITE("animation")
{
    TEST_CASE("Animator moves a Pose and a named child entity along its clip")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        const auto prop = fixture.child(root, "prop");
        fixture.world.begin();
        fixture.run(1, 0.25f);

        CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.25f));
        CHECK(near(fixture.joint(root, 0).location, { 0.5f, 0.0f, 1.0f }));
        CHECK(near(fixture.joint(root, 1).rotation, aroundZ(22.5f)));
        CHECK(near(fixture.registry().get<Transform>(prop).location, { 0.0f, 0.0f, 0.25f }));

        fixture.run(1, 0.25f);
        CHECK(near(fixture.joint(root, 0).location, { 1.0f, 0.0f, 1.0f }));
        CHECK(near(fixture.registry().get<Transform>(prop).location, { 0.0f, 0.0f, 0.5f }));
        // The node-animated child moves every frame, so it is dynamic
        CHECK(fixture.registry().has<DynamicTag>(prop));
        CHECK_FALSE(fixture.registry().has<DynamicTag>(root));
    }

    TEST_CASE("Animation Pose matrices compose the joints down the hierarchy")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.5f);

        const auto& pose = fixture.registry().get<Pose>(root);
        REQUIRE(pose.matrices.size() == 2);
        const auto hip = math::transformMatrix(math::Float3{ 1.0f, 0.0f, 1.0f }, math::Quat::identity(), math::Float3{ 1.0f });
        const auto spine = hip * math::transformMatrix(math::Float3{ 0.0f, 0.0f, 0.5f }, aroundZ(45.0f), math::Float3{ 1.0f });
        CHECK(near(pose.matrices[0], hip));
        CHECK(near(pose.matrices[1], spine));
        // The spine sits half a meter above the hip
        CHECK(near(math::Float3{ pose.matrices[1].column(3) }, { 1.0f, 0.0f, 1.5f }));

        const auto matrix = animation::jointMatrix(Entity{ fixture.registry(), root }, "spine");
        REQUIRE(matrix);
        CHECK(near(*matrix, spine));
        CHECK_FALSE(animation::jointMatrix(Entity{ fixture.registry(), root }, "tail"));
    }

    TEST_CASE("Animation Pose composes a joint through its parent offset")
    {
        Fixture fixture;
        // One Pose in its bind pose, one played by a clip that turns tip by 90 degrees about z over a second
        const auto still = fixture.registry().create("Still");
        fixture.registry().add<Pose>(still, Pose{ .skeleton = makeOffsetSkeleton() });
        const auto played = fixture.registry().create("Played");
        fixture.registry().add<Pose>(played, Pose{ .skeleton = makeOffsetSkeleton() });
        fixture.registry().add<Animator>(played, Animator{ .clip = makeClip({ rotation("tip", aroundZ(0.0f), aroundZ(90.0f)) }) });
        fixture.world.begin();
        fixture.run(1, 0.5f);

        const auto upper = math::transformMatrix(math::Float3{ 0.0f, 0.0f, 1.0f }, math::Quat::identity(), math::Float3{ 1.0f });
        const auto& bind = fixture.registry().get<Pose>(still).matrices;
        REQUIRE(bind.size() == 2);
        CHECK(near(bind[0], upper));
        CHECK(near(bind[1], upper * helperOffset() * math::transformMatrix(math::Float3{ 0.0f, 0.0f, 0.5f }, math::Quat::identity(), math::Float3{ 1.0f })));
        // The node moves tip by 1 along x; its turn about z leaves tip's height
        CHECK(near(math::Float3{ bind[1].column(3) }, { 1.0f, 0.0f, 1.5f }));

        const auto& posed = fixture.registry().get<Pose>(played).matrices;
        REQUIRE(posed.size() == 2);
        CHECK(near(posed[1], upper * helperOffset() * math::transformMatrix(math::Float3{ 0.0f, 0.0f, 0.5f }, aroundZ(45.0f), math::Float3{ 1.0f })));
        // Turned by the node's 90 degrees and the clip's 45
        CHECK(near(math::decomposeTRS(posed[1]).rotation, aroundZ(135.0f)));
    }

    TEST_CASE("Animation Pose keeps last update's matrices for motion vectors")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.25f);
        const auto first = fixture.registry().get<Pose>(root).matrices;
        fixture.run(1, 0.25f);
        const auto& pose = fixture.registry().get<Pose>(root);
        REQUIRE(pose.previousMatrices.size() == first.size());
        CHECK(near(pose.previousMatrices[0], first[0]));
        CHECK_FALSE(near(pose.matrices[0], first[0]));
    }

    TEST_CASE("Animation Pose starts at the bind pose and is rebuilt for another skeleton")
    {
        Fixture fixture;
        const auto entity = fixture.registry().create("Statue");
        fixture.registry().add<Pose>(entity, Pose{ .skeleton = makeSkeleton() });
        fixture.world.begin();
        fixture.run(1, 0.1f);

        auto& pose = fixture.registry().get<Pose>(entity);
        REQUIRE(pose.joints.size() == 2);
        CHECK(near(pose.joints[1].location, { 0.0f, 0.0f, 0.5f }));
        CHECK(near(math::Float3{ pose.matrices[1].column(3) }, { 0.0f, 0.0f, 1.5f }));
        CHECK(pose.previousMatrices.size() == 2);

        // A skeleton of one joint replaces it
        auto single = std::make_shared<assets::Skeleton>();
        single->joints.push_back(assets::Joint{ .name = "root", .parent = std::nullopt, .translation = { 3.0f, 0.0f, 0.0f } });
        pose.skeleton = assets::AssetRef<assets::Skeleton>::ready(assets::AssetId{ 2 }, single);
        fixture.run(1, 0.1f);
        const auto& rebuilt = fixture.registry().get<Pose>(entity);
        REQUIRE(rebuilt.joints.size() == 1);
        CHECK(near(math::Float3{ rebuilt.matrices[0].column(3) }, { 3.0f, 0.0f, 0.0f }));
        CHECK(rebuilt.previousMatrices.size() == 1);

        // Without a loaded skeleton the members are empty
        fixture.registry().get<Pose>(entity).skeleton = assets::AssetRef<assets::Skeleton>{ assets::AssetId{ 3 } };
        fixture.run(1, 0.1f);
        CHECK(fixture.registry().get<Pose>(entity).joints.empty());
        CHECK(fixture.registry().get<Pose>(entity).matrices.empty());
    }

    TEST_CASE("Animator drives two Poses below it")
    {
        Fixture fixture;
        const auto root = fixture.registry().create("Root");
        fixture.registry().add<Animator>(root, Animator{ .clip = walkClip() });
        const auto body = fixture.registry().create("Body");
        const auto armor = fixture.registry().create("Armor");
        REQUIRE(fixture.registry().setParent(body, root));
        REQUIRE(fixture.registry().setParent(armor, body));
        fixture.registry().add<Pose>(body, Pose{ .skeleton = makeSkeleton(1) });
        fixture.registry().add<Pose>(armor, Pose{ .skeleton = makeSkeleton(2) });
        fixture.world.begin();
        fixture.run(1, 0.5f);

        CHECK(near(fixture.joint(body, 0).location, { 1.0f, 0.0f, 1.0f }));
        CHECK(near(fixture.joint(armor, 0).location, { 1.0f, 0.0f, 1.0f }));
        CHECK(near(fixture.joint(armor, 1).rotation, aroundZ(45.0f)));
    }

    TEST_CASE("Animator animates the first named entity below it when no Pose has the joint")
    {
        Fixture fixture;
        const auto root = fixture.registry().create("Root");
        fixture.registry().add<Animator>(root, Animator{ .clip = makeClip({ translation("door", { 0.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 0.0f }) }) });
        const auto frame = fixture.registry().create("Frame");
        const auto door = fixture.registry().create("door");
        const auto handle = fixture.registry().create("Handle");
        const auto other = fixture.registry().create("door");
        REQUIRE(fixture.registry().setParent(frame, root));
        REQUIRE(fixture.registry().setParent(door, frame));
        REQUIRE(fixture.registry().setParent(handle, door));
        REQUIRE(fixture.registry().setParent(other, root));
        fixture.world.begin();
        fixture.run(1, 0.5f);

        // Depth first, so the door below Frame comes before Root's second child
        CHECK(near(fixture.registry().get<Transform>(door).location, { 2.0f, 0.0f, 0.0f }));
        CHECK(near(fixture.registry().get<Transform>(other).location, { 0.0f, 0.0f, 0.0f }));
        // It and everything below it are dynamic
        CHECK(fixture.registry().has<DynamicTag>(door));
        CHECK(fixture.registry().has<DynamicTag>(handle));
        CHECK_FALSE(fixture.registry().has<DynamicTag>(frame));
    }

    TEST_CASE("Animator in edit mode samples its clip at time 0 without advancing")
    {
        Fixture fixture;
        // Time 0 of the clip differs from the bind pose: the hip starts at x = 5
        const auto root = fixture.addCharacter(makeClip({ translation("hip", { 5.0f, 0.0f, 1.0f }, { 7.0f, 0.0f, 1.0f }), translation("prop", { 0.0f, 1.0f, 0.0f }, { 0.0f, 2.0f, 0.0f }) }));
        const auto prop = fixture.child(root, "prop");
        fixture.world.begin(world::UpdateMode::Edit);
        fixture.run(5, 0.1f, world::UpdateMode::Edit);

        const auto& animator = fixture.registry().get<Animator>(root);
        CHECK(animator.time == doctest::Approx(0.0f));
        CHECK_FALSE(animator.playing);
        CHECK(near(fixture.joint(root, 0).location, { 5.0f, 0.0f, 1.0f }));
        CHECK(near(fixture.registry().get<Transform>(prop).location, { 0.0f, 1.0f, 0.0f }));
        // The editor's world is not tagged (a scene file would save the tag)
        CHECK_FALSE(fixture.registry().has<DynamicTag>(prop));

        // An inspector edit of the field a channel drives is overwritten
        fixture.registry().get<Transform>(prop).location = { 9.0f, 9.0f, 9.0f };
        fixture.run(1, 0.1f, world::UpdateMode::Edit);
        CHECK(near(fixture.registry().get<Transform>(prop).location, { 0.0f, 1.0f, 0.0f }));
    }

    TEST_CASE("Animator in edit mode shows the bind pose once its clip is cleared or it is removed")
    {
        Fixture fixture;
        // Time 0 of the clip differs from the bind pose: the hip starts at x = 5
        const auto clip = makeClip({ translation("hip", { 5.0f, 0.0f, 1.0f }, { 7.0f, 0.0f, 1.0f }) });
        const auto root = fixture.addCharacter(clip);
        fixture.world.begin(world::UpdateMode::Edit);
        fixture.run(1, 0.1f, world::UpdateMode::Edit);
        REQUIRE(near(fixture.joint(root, 0).location, { 5.0f, 0.0f, 1.0f }));

        SUBCASE("clip cleared")
        {
            fixture.registry().get<Animator>(root).clip = {};
            fixture.run(1, 0.1f, world::UpdateMode::Edit);
            CHECK(near(fixture.joint(root, 0).location, { 0.0f, 0.0f, 1.0f }));

            // Giving the clip back shows its first frame again
            fixture.registry().get<Animator>(root).clip = clip;
            fixture.run(1, 0.1f, world::UpdateMode::Edit);
            CHECK(near(fixture.joint(root, 0).location, { 5.0f, 0.0f, 1.0f }));
        }
        SUBCASE("Animator removed")
        {
            fixture.registry().remove<Animator>(root);
            fixture.run(1, 0.1f, world::UpdateMode::Edit);
            CHECK(near(fixture.joint(root, 0).location, { 0.0f, 0.0f, 1.0f }));
        }
    }

    TEST_CASE("Animator in a paused play world holds its pose")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.5f);
        // The editor updates a paused play world in edit mode, and a time scale of 0 pauses a playing one
        fixture.run(3, 0.1f, world::UpdateMode::Edit);
        CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.5f));
        CHECK(near(fixture.joint(root, 0).location, { 1.0f, 0.0f, 1.0f }));
        fixture.world.setTimeScale(0.0f);
        fixture.run(3, 0.1f);
        CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.5f));
        CHECK(near(fixture.joint(root, 0).location, { 1.0f, 0.0f, 1.0f }));
    }

    TEST_CASE("Animator tags its node-animated entity once a world bound in edit mode plays")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        const auto prop = fixture.child(root, "prop");
        fixture.world.begin();
        // A play world that starts paused is updated in edit mode first
        fixture.run(1, 0.1f, world::UpdateMode::Edit);
        CHECK_FALSE(fixture.registry().has<DynamicTag>(prop));
        fixture.run(1, 0.1f);
        CHECK(fixture.registry().has<DynamicTag>(prop));
    }

    TEST_CASE("Animator stopped holds its pose and play continues from there")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.25f);
        REQUIRE(animation::stop(Entity{ fixture.registry(), root }));
        fixture.run(3, 0.25f);
        CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.25f));
        CHECK(near(fixture.joint(root, 0).location, { 0.5f, 0.0f, 1.0f }));

        REQUIRE(animation::play(Entity{ fixture.registry(), root }));
        fixture.run(1, 0.25f);
        CHECK(near(fixture.joint(root, 0).location, { 1.0f, 0.0f, 1.0f }));
        CHECK_FALSE(animation::play(Entity{ fixture.registry(), fixture.registry().create("No Animator") }));
    }

    TEST_CASE("animation::play on a registry without an AnimationSystem sets the Animator playing")
    {
        world::Registry registry;
        const auto entity = registry.create("Character");
        registry.add<Animator>(entity, Animator{ .clip = walkClip() });
        REQUIRE_FALSE(registry.get<Animator>(entity).playing);
        CHECK(animation::play(Entity{ registry, entity }));
        CHECK(registry.get<Animator>(entity).playing);
    }

    TEST_CASE("Animator without playOnBegin waits for play")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.registry().get<Animator>(root).playOnBegin = false;
        fixture.world.begin();
        fixture.run(2, 0.25f);
        CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.0f));
        CHECK(near(fixture.joint(root, 0).location, { 0.0f, 0.0f, 1.0f }));
    }

    TEST_CASE("Animator looping wraps its time and one that doesn't stops at the end")
    {
        SUBCASE("looping")
        {
            Fixture fixture;
            const auto root = fixture.addCharacter(walkClip());
            fixture.world.begin();
            fixture.run(5, 0.25f);
            CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.25f));
            CHECK(near(fixture.joint(root, 0).location, { 0.5f, 0.0f, 1.0f }));
            CHECK(fixture.registry().get<Animator>(root).playing);
        }
        SUBCASE("not looping")
        {
            Fixture fixture;
            const auto root = fixture.addCharacter(walkClip(), false);
            fixture.world.begin();
            fixture.run(5, 0.25f);
            const auto& animator = fixture.registry().get<Animator>(root);
            CHECK(animator.time == doctest::Approx(1.0f));
            CHECK_FALSE(animator.playing);
            CHECK(near(fixture.joint(root, 0).location, { 2.0f, 0.0f, 1.0f }));
            // Play starts it over
            REQUIRE(animation::play(Entity{ fixture.registry(), root }));
            fixture.run(1, 0.25f);
            CHECK(near(fixture.joint(root, 0).location, { 0.5f, 0.0f, 1.0f }));
        }
        SUBCASE("backwards")
        {
            Fixture fixture;
            const auto root = fixture.addCharacter(walkClip());
            fixture.registry().get<Animator>(root).speed = -1.0f;
            fixture.world.begin();
            fixture.run(1, 0.25f);
            CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.75f));
            CHECK(near(fixture.joint(root, 0).location, { 1.5f, 0.0f, 1.0f }));
        }
    }

    TEST_CASE("Animator played backwards without looping plays from its clip's end")
    {
        // A 1 s clip whose frame at 0 holds the hip away from its bind pose, at x = 5
        const std::vector<AnimationChannel> channels{ translation("hip", { 5.0f, 0.0f, 1.0f }, { 7.0f, 0.0f, 1.0f }) };
        const auto backwards = makeClip(channels, 103);
        Fixture fixture;
        auto& registry = fixture.registry();
        // Four updates of 0.25 s from the clip's end; the joints are checked unless a fade blends them
        const auto playsToZero = [&](world::Entity root, bool checkJoints) {
            for (const float time : { 0.75f, 0.5f, 0.25f })
            {
                CAPTURE(time);
                fixture.run(1, 0.25f);
                CHECK(registry.get<Animator>(root).time == doctest::Approx(time));
                CHECK(registry.get<Animator>(root).playing);
            }
            fixture.run(1, 0.25f);
            CHECK(registry.get<Animator>(root).time == doctest::Approx(0.0f));
            CHECK_FALSE(registry.get<Animator>(root).playing);
            if (checkJoints)
                CHECK(near(fixture.joint(root, 0).location, { 5.0f, 0.0f, 1.0f }));
        };

        SUBCASE("started by playOnBegin")
        {
            const auto root = fixture.addCharacter(backwards, false);
            registry.get<Animator>(root).speed = -1.0f;
            fixture.world.begin();
            playsToZero(root, true);
        }
        SUBCASE("started by play with the clip")
        {
            const auto root = fixture.addCharacter(walkClip(), false);
            registry.get<Animator>(root).speed = -1.0f;
            registry.get<Animator>(root).playOnBegin = false;
            fixture.world.begin();
            fixture.run(1, 0.25f);
            REQUIRE(animation::play(Entity{ registry, root }, backwards));
            // A loaded clip starts at once
            CHECK(registry.get<Animator>(root).time == doctest::Approx(1.0f));
            playsToZero(root, true);
        }
        SUBCASE("started by crossFade")
        {
            const auto root = fixture.addCharacter(walkClip(), false);
            registry.get<Animator>(root).playOnBegin = false;
            fixture.world.begin();
            fixture.run(1, 0.25f);
            registry.get<Animator>(root).speed = -1.0f;
            REQUIRE(animation::crossFade(Entity{ registry, root }, backwards, 2.0f));
            playsToZero(root, false);
        }
        SUBCASE("started by play while its clip is still loading")
        {
            const auto pending = pendingClip(104);
            const auto root = fixture.addCharacter(pending, false);
            registry.get<Animator>(root).speed = -1.0f;
            registry.get<Animator>(root).playOnBegin = false;
            fixture.world.begin();
            REQUIRE(animation::play(Entity{ registry, root }));
            fixture.run(1, 0.25f);
            load(pending, channels);
            playsToZero(root, true);
        }
        SUBCASE("a time set right after play is kept")
        {
            const auto root = fixture.addCharacter(backwards, false);
            registry.get<Animator>(root).speed = -1.0f;
            fixture.world.begin();
            fixture.run(1, 0.25f);
            REQUIRE(animation::play(Entity{ registry, root }, backwards));
            registry.get<Animator>(root).time = 0.5f;
            fixture.run(1, 0.25f);
            CHECK(registry.get<Animator>(root).time == doctest::Approx(0.25f));
            CHECK(registry.get<Animator>(root).playing);
        }
    }

    TEST_CASE("Animator stopped mid-clip and played while its clip is still loading resumes there")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto pending = pendingClip(104);
        const auto root = fixture.addCharacter(pending, false);
        registry.get<Animator>(root).playOnBegin = false;
        fixture.world.begin();
        // As a save game restores it
        registry.get<Animator>(root).time = 0.5f;
        REQUIRE(animation::play(Entity{ registry, root }));
        load(pending, { translation("hip", { 0.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 1.0f }) });
        fixture.run(1, 0.25f);
        CHECK(registry.get<Animator>(root).time == doctest::Approx(0.75f));
        CHECK(registry.get<Animator>(root).playing);
        CHECK(near(fixture.joint(root, 0).location, { 1.5f, 0.0f, 1.0f }));
    }

    TEST_CASE("Animator cross-fade blends both clips halfway through the fade")
    {
        Fixture fixture;
        // Both clips hold still: the walk's hip at x = 0, the run's at x = 4 and turned by 90 degrees
        const auto walk = makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 1.0f }), rotation("hip", aroundZ(0.0f), aroundZ(0.0f)) }, 100);
        const auto run = makeClip({ translation("hip", { 4.0f, 0.0f, 1.0f }, { 4.0f, 0.0f, 1.0f }), rotation("hip", aroundZ(90.0f), aroundZ(90.0f)) }, 101);
        const auto root = fixture.addCharacter(walk);
        fixture.world.begin();
        fixture.run(1, 0.1f);
        REQUIRE(animation::crossFade(Entity{ fixture.registry(), root }, run, 1.0f));
        fixture.run(1, 0.5f);

        CHECK(near(fixture.joint(root, 0).location, { 2.0f, 0.0f, 1.0f }));
        CHECK(near(fixture.joint(root, 0).rotation, aroundZ(45.0f)));
        CHECK(fixture.registry().get<Animator>(root).fadeFrom);

        fixture.run(1, 0.5f);
        CHECK(near(fixture.joint(root, 0).location, { 4.0f, 0.0f, 1.0f }));
        CHECK_FALSE(fixture.registry().get<Animator>(root).fadeFrom);
        CHECK(fixture.registry().get<Animator>(root).clip == run);
    }

    TEST_CASE("Animator cross-fade blends each joint linearly towards its bind pose or its new clip")
    {
        // The walk holds the hip at x = 3; the run holds the hip and the spine turned by 90 degrees. Only the walk drives
        // the hip's translation and only the run the spine, so the hip's translation fades to its bind value although
        // the run drives its rotation.
        const auto walk = makeClip({ translation("hip", { 3.0f, 0.0f, 1.0f }, { 3.0f, 0.0f, 1.0f }) }, 100);
        const auto run = makeClip({ rotation("hip", aroundZ(90.0f), aroundZ(90.0f)), rotation("spine", aroundZ(90.0f), aroundZ(90.0f)) }, 101);
        for (const float step : { 0.25f, 0.125f })
        {
            CAPTURE(step);
            Fixture fixture;
            const auto root = fixture.addCharacter(walk);
            fixture.world.begin();
            fixture.run(1, 0.1f);
            REQUIRE(animation::crossFade(Entity{ fixture.registry(), root }, run, 1.0f));

            // The same values at each quarter of the fade, whatever the step
            const int steps = static_cast<int>(0.25f / step);
            for (int quarter = 1; quarter <= 3; ++quarter)
            {
                CAPTURE(quarter);
                fixture.run(steps, step);
                const float share = static_cast<float>(quarter) * 0.25f;
                CHECK(near(fixture.joint(root, 0).location, { 3.0f * (1.0f - share), 0.0f, 1.0f }));
                CHECK(near(fixture.joint(root, 0).rotation, aroundZ(90.0f * share)));
                CHECK(near(fixture.joint(root, 1).location, { 0.0f, 0.0f, 0.5f }));
                CHECK(near(fixture.joint(root, 1).rotation, aroundZ(90.0f * share)));
            }
        }
    }

    TEST_CASE("Animator cross-fading below another Animator blends over what that one wrote")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        // Both drive the Pose on the body. The outer Animator, which goes first, holds the hip at x = 4 and turns both joints.
        // The inner one fades from a clip that turns the spine further to one that holds the hip at x = 8.
        const auto outer = registry.create("Outer");
        const auto body = registry.create("Body");
        REQUIRE(registry.setParent(body, outer));
        registry.add<Pose>(body, Pose{ .skeleton = makeSkeleton() });
        registry.add<Animator>(body, Animator{ .clip = makeClip({ rotation("spine", aroundZ(90.0f), aroundZ(90.0f)) }, 100) });
        registry.add<Animator>(outer, Animator{ .clip = makeClip({ translation("hip", { 4.0f, 0.0f, 1.0f }, { 4.0f, 0.0f, 1.0f }), rotation("hip", aroundZ(30.0f), aroundZ(30.0f)), rotation("spine", aroundZ(30.0f), aroundZ(30.0f)) }, 101) });
        fixture.world.begin();
        fixture.run(1, 0.1f);
        REQUIRE(animation::crossFade(Entity{ registry, body }, makeClip({ translation("hip", { 8.0f, 0.0f, 1.0f }, { 8.0f, 0.0f, 1.0f }) }, 102), 1.0f));
        fixture.run(1, 0.5f);

        // Halfway from the outer one's value to the new clip's, and from the old clip's to the bind
        // pose, not to what the outer one wrote
        CHECK(near(fixture.joint(body, 0).location, { 6.0f, 0.0f, 1.0f }));
        CHECK(near(fixture.joint(body, 1).rotation, aroundZ(45.0f)));
        // Neither of the inner one's clips drives it
        CHECK(near(fixture.joint(body, 0).rotation, aroundZ(30.0f)));
    }

    TEST_CASE("Animator cross-fade writes an entity's old clip and blends the new one over it")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto root = registry.create("Root");
        const auto add = [&](std::string name) {
            const auto entity = registry.create(std::move(name));
            REQUIRE(registry.setParent(entity, root));
            return entity;
        };
        const auto both = add("both");
        const auto oldOnly = add("old");
        const auto newOnly = add("new");
        const auto along = [](std::string target, float from, float to) { return translation(std::move(target), { from, 0.0f, 0.0f }, { to, 0.0f, 0.0f }); };
        registry.add<Animator>(root, Animator{ .clip = makeClip({ along("both", 0.0f, 2.0f), along("old", 0.0f, 2.0f) }, 100) });
        fixture.world.begin();
        fixture.run(1, 0.1f);
        REQUIRE(animation::crossFade(Entity{ registry, root }, makeClip({ along("both", 4.0f, 4.0f), along("new", 4.0f, 4.0f) }, 101), 1.0f));
        fixture.run(1, 0.5f);

        // The old clip is at 0.6 s
        CHECK(near(registry.get<Transform>(both).location, { 2.6f, 0.0f, 0.0f }));
        // No bind value to fade to
        CHECK(near(registry.get<Transform>(oldOnly).location, { 1.2f, 0.0f, 0.0f }));
        CHECK(near(registry.get<Transform>(newOnly).location, { 2.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("Animator cross-fading to a clip still loading holds the clip it fades from")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.25f);
        const auto run = pendingClip(101);
        REQUIRE(animation::crossFade(Entity{ fixture.registry(), root }, run, 1.0f));

        // The walk at 0.25 s, not the bind pose, and the fade waits
        for (int frame = 0; frame < 2; ++frame)
        {
            fixture.run(1, 0.25f);
            CHECK(near(fixture.joint(root, 0).location, { 0.5f, 0.0f, 1.0f }));
            CHECK(near(fixture.joint(root, 1).rotation, aroundZ(22.5f)));
        }
        CHECK(fixture.registry().get<Animator>(root).fadeElapsed == doctest::Approx(0.0f));

        // Loaded, the run holds the hip at x = 4: half the fade blends it with the walk at 0.75 s, and the spine, which
        // only the walk turns (by 67.5 degrees then), halfway to its bind pose
        load(run, { translation("hip", { 4.0f, 0.0f, 1.0f }, { 4.0f, 0.0f, 1.0f }) });
        fixture.run(1, 0.5f);
        CHECK(near(fixture.joint(root, 0).location, { 2.75f, 0.0f, 1.0f }));
        CHECK(near(fixture.joint(root, 1).rotation, aroundZ(33.75f)));
    }

    TEST_CASE("Animator blend plays both clips at the same share of their length")
    {
        Fixture fixture;
        const auto walk = makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }), rotation("spine", aroundZ(0.0f), aroundZ(40.0f)) }, 110);
        const auto run = makeClip({ translation("hip", { 10.0f, 0.0f, 1.0f }, { 14.0f, 0.0f, 1.0f }, 2.0f), rotation("spine", aroundZ(20.0f), aroundZ(100.0f), 2.0f) }, 111);
        const auto root = fixture.addBlend(walk, run, 0.5f);
        fixture.world.begin();

        // A cycle takes 1.5 s: each step of 0.375 s is a quarter of it, in the walk's seconds too
        for (const float share : { 0.25f, 0.5f, 0.75f, 0.0f, 0.25f })
        {
            CAPTURE(share);
            fixture.run(1, 0.375f);
            CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(share));
            CHECK(fixture.hipX(root) == doctest::Approx(5.0f + 2.5f * share));
            CHECK(near(fixture.joint(root, 1).rotation, aroundZ(10.0f + 60.0f * share)));
        }
    }

    TEST_CASE("Animator blend plays one clip alone at either end")
    {
        Fixture fixture;
        // Only the walk drives the spine
        const auto walk = makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }), rotation("spine", aroundZ(40.0f), aroundZ(40.0f)) }, 110);
        // A share outside 0 to 1 counts as the nearer end
        const auto asWalk = { fixture.addBlend(walk, longRun(), 0.0f), fixture.addBlend(walk, longRun(), -1.0f) };
        const auto asRun = { fixture.addBlend(walk, longRun(), 1.0f), fixture.addBlend(walk, longRun(), 3.0f) };
        fixture.world.begin();
        for (int frame = 1; frame <= 7; ++frame)
        {
            CAPTURE(frame);
            fixture.run(1, 0.25f);
            const float seconds = static_cast<float>(frame) * 0.25f;
            for (const auto root : asWalk)
            {
                CHECK(fixture.hipX(root) == doctest::Approx(std::fmod(seconds, 1.0f)));
                CHECK(near(fixture.joint(root, 1).rotation, aroundZ(40.0f)));
            }
            for (const auto root : asRun)
            {
                CHECK(fixture.hipX(root) == doctest::Approx(10.0f + 2.0f * seconds));
                CHECK(near(fixture.joint(root, 1).rotation, math::Quat::identity()));
            }
        }
    }

    TEST_CASE("Animator blend stops both clips at their ends without loop")
    {
        Fixture fixture;
        const auto forwards = fixture.addBlend(slowWalk(), longRun(), 0.5f, false);
        const auto backwards = fixture.addBlend(slowWalk(), longRun(), 0.5f, false);
        fixture.registry().get<Animator>(backwards).speed = -1.0f;
        fixture.world.begin();
        fixture.run(1, 0.75f);
        CHECK(fixture.hipX(forwards) == doctest::Approx(6.25f));
        CHECK(fixture.hipX(backwards) == doctest::Approx(6.25f));
        fixture.run(3, 0.375f);
        CHECK(fixture.hipX(forwards) == doctest::Approx(7.5f));
        CHECK_FALSE(fixture.registry().get<Animator>(forwards).playing);
        CHECK(fixture.hipX(backwards) == doctest::Approx(5.0f));
        CHECK_FALSE(fixture.registry().get<Animator>(backwards).playing);

        // play starts both over
        REQUIRE(animation::play(Entity{ fixture.registry(), forwards }));
        fixture.run(1, 0.375f);
        CHECK(fixture.hipX(forwards) == doctest::Approx(5.625f));
    }

    TEST_CASE("Animator blend keeps the cycle's length beside a clip of no length")
    {
        // A pose: its one key holds the hip at x = 20
        const auto still = makeClip({ AnimationChannel{ .target = "hip", .property = AnimationProperty::Translation, .interpolation = AnimationInterpolation::Linear, .times = { 0.0f }, .vectors = { { 20.0f, 0.0f, 1.0f } }, .rotations = {} } }, 112);
        Fixture fixture;
        const auto first = fixture.addBlend(still, longRun(), 0.25f);
        const auto second = fixture.addBlend(longRun(), still, 0.75f);
        fixture.world.begin();
        for (const float seconds : { 0.5f, 1.0f, 1.5f, 0.0f })
        {
            CAPTURE(seconds);
            fixture.run(1, 0.5f);
            for (const auto root : { first, second })
            {
                CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(seconds));
                CHECK(fixture.hipX(root) == doctest::Approx(20.0f * 0.75f + (10.0f + 2.0f * seconds) * 0.25f));
            }
        }
    }

    TEST_CASE("Animator blend mixes a property only one clip drives with its bind value, or takes an entity's as it is")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto hold = [](std::string target, float x) { return translation(std::move(target), { x, 0.0f, 0.0f }, { x, 0.0f, 0.0f }); };
        const auto turn = [](std::string target) { return rotation(std::move(target), aroundZ(80.0f), aroundZ(80.0f)); };
        // Only the first clip turns the hip, only the second the spine
        const auto root = fixture.addBlend(makeClip({ turn("hip"), hold("prop", 1.0f), hold("first", 2.0f) }, 110), makeClip({ turn("spine"), hold("prop", 5.0f), hold("second", 6.0f) }, 111), 0.25f);
        const auto first = registry.create("first");
        const auto second = registry.create("second");
        REQUIRE(registry.setParent(first, root));
        REQUIRE(registry.setParent(second, root));
        fixture.world.begin();
        fixture.run(2, 0.1f);

        CHECK(near(fixture.joint(root, 0).rotation, aroundZ(60.0f)));
        CHECK(near(fixture.joint(root, 1).rotation, aroundZ(20.0f)));
        CHECK(near(registry.get<Transform>(fixture.child(root, "prop")).location, { 2.0f, 0.0f, 0.0f }));
        CHECK(near(registry.get<Transform>(first).location, { 2.0f, 0.0f, 0.0f }));
        CHECK(near(registry.get<Transform>(second).location, { 6.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("Animator blend plays the clip that has loaded alone until the other has")
    {
        Fixture fixture;
        const auto pendingRun = pendingClip(111);
        const auto pendingWalk = pendingClip(110);
        const auto walks = fixture.addBlend(slowWalk(), pendingRun, 0.5f);
        const auto runs = fixture.addBlend(pendingWalk, longRun(), 0.5f);
        const auto neither = fixture.addBlend(pendingWalk, pendingRun, 0.5f);
        fixture.world.begin();
        fixture.run(1, 0.5f);
        // Each at its own length
        CHECK(fixture.hipX(walks) == doctest::Approx(0.5f));
        CHECK(fixture.hipX(runs) == doctest::Approx(11.0f));
        CHECK(near(fixture.joint(neither, 0).location, { 0.0f, 0.0f, 1.0f }));

        // The walk goes on from its half, the run from its quarter; the one that waited starts now
        load(pendingRun, longRunChannels());
        load(pendingWalk, { translation("hip", { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) });
        fixture.run(1, 0.375f);
        CHECK(fixture.hipX(walks) == doctest::Approx(5.0f + 2.5f * 0.75f));
        CHECK(fixture.hipX(runs) == doctest::Approx(5.0f + 2.5f * 0.5f));
        CHECK(fixture.hipX(neither) == doctest::Approx(5.0f + 2.5f * 0.25f));
    }

    TEST_CASE("Animator blend stopped where a save game left it keeps its time while its clips load")
    {
        Fixture fixture;
        const auto pendingWalk = pendingClip(110);
        const auto root = fixture.addBlend(pendingWalk, longRun(), 0.5f);
        auto& animator = fixture.registry().get<Animator>(root);
        animator.time = 0.5f;
        animator.playing = false;
        animator.stateSet = true;
        fixture.world.begin();
        fixture.run(2, 0.25f);
        load(pendingWalk, { translation("hip", { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) });
        fixture.run(1, 0.25f);
        CHECK(animator.time == doctest::Approx(0.5f));
        CHECK(fixture.hipX(root) == doctest::Approx(6.25f));
    }

    TEST_CASE("Animator blend shows in edit mode at its time")
    {
        Fixture fixture;
        const auto root = fixture.addBlend(slowWalk(), longRun(), 0.5f);
        fixture.run(1, 0.5f, world::UpdateMode::Edit);
        CHECK(fixture.hipX(root) == doctest::Approx(5.0f));
        fixture.registry().get<Animator>(root).blend = 0.75f;
        fixture.run(1, 0.5f, world::UpdateMode::Edit);
        CHECK(fixture.hipX(root) == doctest::Approx(7.5f));
        CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.0f));
    }

    TEST_CASE("Animator blend cross-fades out from the blended pose")
    {
        Fixture fixture;
        const auto root = fixture.addBlend(slowWalk(), longRun(), 0.5f);
        fixture.world.begin();
        fixture.run(1, 0.375f);
        REQUIRE(fixture.hipX(root) == doctest::Approx(5.625f));

        const auto jump = makeClip({ translation("hip", { 1.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) }, 113);
        REQUIRE(animation::crossFade(Entity{ fixture.registry(), root }, jump, 1.0f));
        const auto& animator = fixture.registry().get<Animator>(root);
        CHECK_FALSE(animator.blendClip);
        // Not a step later, the pose is the same
        fixture.run(1, 0.0f);
        CHECK(fixture.hipX(root) == doctest::Approx(5.625f));
        // Both of the old clips play on in step
        fixture.run(1, 0.75f);
        CHECK(fixture.hipX(root) == doctest::Approx(0.25f * (5.0f + 2.5f * 0.75f) + 0.75f));
        fixture.run(1, 0.25f);
        CHECK(fixture.hipX(root) == doctest::Approx(1.0f));
        CHECK_FALSE(animator.fadeFrom);
        CHECK_FALSE(animator.fadeFromBlendClip);
    }

    TEST_CASE("Animator blend cross-fades out from the one clip that has loaded")
    {
        Fixture fixture;
        const auto pendingWalk = pendingClip(110);
        const auto root = fixture.addBlend(pendingWalk, longRun(), 0.5f);
        fixture.world.begin();
        fixture.run(1, 0.5f);
        REQUIRE(animation::crossFade(Entity{ fixture.registry(), root }, makeClip({ translation("hip", { 1.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) }, 113), 1.0f));
        load(pendingWalk, { translation("hip", { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) });
        fixture.run(1, 0.0f);
        CHECK(fixture.hipX(root) == doctest::Approx(11.0f));
    }

    TEST_CASE("Animator blend ends when another clip is played")
    {
        Fixture fixture;
        const auto root = fixture.addBlend(longRun(), longRun(), 0.5f);
        fixture.world.begin();
        fixture.run(1, 0.5f);
        REQUIRE(animation::play(Entity{ fixture.registry(), root }, slowWalk()));
        fixture.run(1, 0.25f);
        CHECK_FALSE(fixture.registry().get<Animator>(root).blendClip);
        CHECK(fixture.hipX(root) == doctest::Approx(0.25f));
    }

    TEST_CASE("Animator blendClips plays the two clips around the value and the outer one alone beyond them")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto idle = makeClip({ translation("hip", { -4.0f, 0.0f, 1.0f }, { -4.0f, 0.0f, 1.0f }) }, 109);
        const std::array points{ ClipPoint{ .clip = idle, .at = 0.0f }, ClipPoint{ .clip = slowWalk(), .at = 1.0f }, ClipPoint{ .clip = longRun(), .at = 3.0f } };
        const auto root = fixture.addCharacter(idle);
        auto& animator = registry.get<Animator>(root);
        animator.playOnBegin = false;
        fixture.world.begin();

        struct Expected
        {
            float value;
            std::size_t clip;
            std::optional<std::size_t> blendClip;
            float blend;
        };
        for (const auto& expected : { Expected{ -1.0f, 0, std::nullopt, 0.0f }, Expected{ 0.25f, 0, 1, 0.25f }, Expected{ 1.0f, 1, 2, 0.0f }, Expected{ 2.0f, 1, 2, 0.5f }, Expected{ 3.0f, 2, std::nullopt, 0.0f }, Expected{ 9.0f, 2, std::nullopt, 0.0f }, Expected{ 0.5f, 0, 1, 0.5f } })
        {
            CAPTURE(expected.value);
            CHECK(animation::blendClips(Entity{ registry, root }, points, expected.value, 0.2f));
            CHECK(animator.playing);
            CHECK(animator.clip == points.at(expected.clip).clip);
            CHECK(animator.blendClip == (expected.blendClip ? points.at(*expected.blendClip).clip : assets::AssetRef<AnimationClip>{}));
            CHECK(animator.blend == doctest::Approx(expected.blend));
            CHECK_FALSE(animator.fadeFrom);
        }

        // Alone at its own length: the run's hip moves by 2 a second
        animator.time = 0.0f;
        REQUIRE(animation::blendClips(Entity{ registry, root }, points, 9.0f, 0.2f));
        animator.time = 0.0f;
        fixture.run(1, 0.5f);
        CHECK(fixture.hipX(root) == doctest::Approx(11.0f));
    }

    TEST_CASE("Animator blendClips keeps the share of the cycle when the clips change")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto trot = makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 4.0f, 0.0f, 1.0f }, 4.0f) }, 109);
        const std::array points{ ClipPoint{ .clip = trot, .at = 0.0f }, ClipPoint{ .clip = slowWalk(), .at = 1.0f }, ClipPoint{ .clip = longRun(), .at = 2.0f } };
        const auto root = fixture.addCharacter(trot);
        fixture.world.begin();
        fixture.run(1, 1.0f);
        auto& animator = registry.get<Animator>(root);
        const auto shareAfter = [&](float value) {
            REQUIRE(animation::blendClips(Entity{ registry, root }, points, value, 0.2f));
            CHECK_FALSE(animator.fadeFrom);
            return animator.time / animator.clip->duration;
        };
        // A quarter into the trot
        CHECK(shareAfter(0.5f) == doctest::Approx(0.25f));
        CHECK(shareAfter(1.5f) == doctest::Approx(0.25f));
        // The pose is that share of both clips, and goes on from there
        fixture.run(1, 0.0f);
        CHECK(fixture.hipX(root) == doctest::Approx(5.625f));
        fixture.run(1, 0.375f);
        CHECK(fixture.hipX(root) == doctest::Approx(6.25f));
        CHECK(shareAfter(5.0f) == doctest::Approx(0.5f));
        fixture.run(1, 0.0f);
        CHECK(fixture.hipX(root) == doctest::Approx(12.0f));
        CHECK(shareAfter(1.0f) == doctest::Approx(0.5f));
        CHECK(shareAfter(-1.0f) == doctest::Approx(0.5f));
    }

    TEST_CASE("Animator blendClips fades in from a clip that is not among the points")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto jump = makeClip({ translation("hip", { 1.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) }, 113);
        const std::array points{ ClipPoint{ .clip = slowWalk(), .at = 1.0f }, ClipPoint{ .clip = longRun(), .at = 2.0f } };
        const auto root = fixture.addCharacter(jump);
        fixture.world.begin();
        fixture.run(1, 0.5f);

        // Called every update, it starts the fade once
        for (const float share : { 0.25f, 0.5f, 0.75f, 1.0f })
        {
            CAPTURE(share);
            REQUIRE(animation::blendClips(Entity{ registry, root }, points, 1.5f, 1.5f));
            fixture.run(1, 0.375f);
            // A blend's cycle takes as long as the fade
            const float blended = share < 1.0f ? 5.0f + 2.5f * share : 5.0f;
            CHECK(fixture.hipX(root) == doctest::Approx(math::lerp(1.0f, blended, share)));
        }
        CHECK_FALSE(registry.get<Animator>(root).fadeFrom);
    }

    TEST_CASE("Animator blendClips fades to a blend once both its clips have loaded")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto jump = makeClip({ translation("hip", { 1.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) }, 113);
        const auto pendingRun = pendingClip(111);
        const std::array points{ ClipPoint{ .clip = slowWalk(), .at = 1.0f }, ClipPoint{ .clip = pendingRun, .at = 2.0f } };
        const auto root = fixture.addCharacter(jump);
        fixture.world.begin();
        fixture.run(1, 0.5f);
        for (int frame = 0; frame < 2; ++frame)
        {
            REQUIRE(animation::blendClips(Entity{ registry, root }, points, 1.5f, 1.5f));
            fixture.run(1, 0.375f);
            CHECK(fixture.hipX(root) == doctest::Approx(1.0f));
        }
        load(pendingRun, longRunChannels());
        fixture.run(1, 0.75f);
        CHECK(fixture.hipX(root) == doctest::Approx(0.5f * 1.0f + 0.5f * 6.25f));
    }

    TEST_CASE("Animator cross-fades to the loaded clip of a blend whose other clip has no slot")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto root = fixture.addCharacter(holdAt(1.0f, { "hip" }, 113));
        fixture.world.begin();
        fixture.run(1, 0.25f);
        REQUIRE(animation::crossFade(Entity{ registry, root }, holdAt(3.0f, { "hip" }, 114), 0.5f));
        // Only an ID, which no load fills
        auto& animator = registry.get<Animator>(root);
        animator.blendClip = assets::AssetRef<AnimationClip>{ assets::AssetId{ 115 } };
        animator.blend = 0.5f;
        fixture.run(1, 0.25f);
        CHECK(fixture.hipX(root) == doctest::Approx(2.0f));
        fixture.run(1, 0.25f);
        CHECK(fixture.hipX(root) == doctest::Approx(3.0f));
        CHECK_FALSE(animator.fadeFrom);
    }

    TEST_CASE("Animator blendClips holds the nearer end of its clips until both new ones have loaded")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto idle = makeClip({ translation("hip", { -4.0f, 0.0f, 1.0f }, { -4.0f, 0.0f, 1.0f }) }, 109);
        const auto pendingRun = pendingClip(111);
        const std::array points{ ClipPoint{ .clip = idle, .at = 0.0f }, ClipPoint{ .clip = slowWalk(), .at = 1.0f }, ClipPoint{ .clip = pendingRun, .at = 2.0f } };
        const auto root = fixture.addCharacter(idle);
        auto& animator = registry.get<Animator>(root);
        fixture.world.begin();
        REQUIRE(animation::blendClips(Entity{ registry, root }, points, 0.5f, 0.2f));
        fixture.run(1, 0.25f);

        for (const float value : { 1.5f, 3.0f })
        {
            CAPTURE(value);
            REQUIRE(animation::blendClips(Entity{ registry, root }, points, value, 0.2f));
            CHECK(animator.clip == idle);
            CHECK(animator.blend == doctest::Approx(1.0f));
        }
        fixture.run(1, 0.25f);
        CHECK(fixture.hipX(root) == doctest::Approx(0.5f));

        load(pendingRun, longRunChannels());
        REQUIRE(animation::blendClips(Entity{ registry, root }, points, 1.5f, 0.2f));
        CHECK(animator.blendClip == pendingRun);
        fixture.run(1, 0.0f);
        CHECK(fixture.hipX(root) == doctest::Approx(6.25f));
    }

    TEST_CASE("Animator blendClips without an Animator or points does nothing")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const std::array points{ ClipPoint{ .clip = slowWalk(), .at = 1.0f } };
        CHECK_FALSE(animation::blendClips(Entity{ registry, registry.create("Rock") }, points, 1.0f, 0.2f));
        CHECK_FALSE(animation::blendClips(Entity{ registry, {} }, points, 1.0f, 0.2f));
        const auto root = fixture.addCharacter(longRun());
        CHECK_FALSE(animation::blendClips(Entity{ registry, root }, {}, 1.0f, 0.2f));
        CHECK(registry.get<Animator>(root).clip == longRun());
        CHECK_FALSE(registry.get<Animator>(root).playing);

        // An Animator with no clip starts at once
        registry.get<Animator>(root).clip = {};
        CHECK(animation::blendClips(Entity{ registry, root }, points, 1.0f, 0.2f));
        CHECK(registry.get<Animator>(root).clip == points.front().clip);
        CHECK_FALSE(registry.get<Animator>(root).fadeFrom);
    }

    TEST_CASE("Animator that is stopped plays the clip it is given from its start, and the same clip over")
    {
        Fixture fixture;
        const Entity root{ fixture.registry(), fixture.addCharacter(walkClip()) };
        fixture.world.begin();
        const auto& animator = root.get<Animator>();
        for (const auto& clip : { makeClip({ translation("hip", { 0.0f, 3.0f, 0.0f }, { 0.0f, 5.0f, 0.0f }, 2.0f) }, 102), animator.clip })
        {
            fixture.run(1, 0.5f);
            REQUIRE(animation::stop(root));
            REQUIRE(animation::play(root, clip));
            CHECK(animator.clip == clip);
            CHECK(animator.playing);
            CHECK(animator.time == doctest::Approx(0.0f));
        }
    }

    TEST_CASE("animation calls are refused for an entity without an Animator or AnimationLayer, one that is gone, a null one and a clip that will not come")
    {
        // By what the warning says can't be done, and the component that takes
        const auto clip = walkClip();
        const std::array points{ ClipPoint{ .clip = clip, .at = 1.0f } };
        struct Call
        {
            std::string_view name;
            std::string_view component;
            std::function<bool(Entity)> call;
        };
        const std::vector<Call> calls{
            { "play the animation", "Animator", [](Entity entity) { return animation::play(entity); } },
            { "stop the animation", "Animator", [](Entity entity) { return animation::stop(entity); } },
            { "play the animation", "Animator", [&](Entity entity) { return animation::play(entity, clip); } },
            { "cross-fade the animation", "Animator", [&](Entity entity) { return animation::crossFade(entity, clip, 1.0f); } },
            { "blend the animation", "Animator", [&](Entity entity) { return animation::blendClips(entity, points, 1.0f, 1.0f); } },
            { "play the animation layer", "AnimationLayer", [&](Entity entity) { return animation::playLayer(entity, clip); } },
            { "stop the animation layer", "AnimationLayer", [](Entity entity) { return animation::stopLayer(entity); } },
        };
        // Ten calls in a row log the one line
        const auto checkRefused = [](const std::function<bool(Entity)>& call, Entity entity, std::string_view warning) {
            CAPTURE(warning);
            const LogCapture log;
            for (int i = 0; i < 10; ++i)
                CHECK_FALSE(call(entity));
            CHECK(log.warnings == std::vector{ std::string{ warning } });
        };
        for (const auto& [name, component, call] : calls)
        {
            world::Registry registry; // The calls need no AnimationSystem
            const Entity plain{ registry, registry.create("Plain") };
            const Entity gone{ registry, registry.create("Gone") };
            registry.destroy(gone);
            checkRefused(call, plain, std::format("Cannot {}: it has no {} (entity 'Plain')", name, component));
            checkRefused(call, gone, std::format("Cannot {}: the entity is null or gone (an entity that is gone)", name));
            checkRefused(call, Entity{ registry, {} }, std::format("Cannot {}: the entity is null or gone", name));
            CHECK_FALSE(call(Entity{}));

            const LogCapture log; // The questions never warn
            for (const auto entity : { plain, gone, Entity{ registry, {} }, Entity{} })
            {
                CHECK_FALSE(animation::jointMatrix(entity, "hip"));
                CHECK_FALSE(animation::attachedPose(entity));
            }
            CHECK(log.warnings.empty());
        }

        using Slot = assets::AssetSlot<AnimationClip>;
        constexpr assets::AssetId brokenId{ 105 };
        const assets::AssetRef<AnimationClip> broken{ brokenId, std::make_shared<Slot>(Slot{ .state = assets::AssetState::Failed, .message = "no such file" }) };
        const assets::AssetRef<AnimationClip> unloaded{ assets::AssetId{ 106 } };
        world::Registry registry;
        const Entity hero{ registry, registry.create("Hero") };
        hero.add<Animator>(Animator{ .clip = clip, .time = 0.5f });
        hero.add<AnimationLayer>(AnimationLayer{ .clip = clip, .time = 0.5f, .level = 0.5f });
        for (const auto& [bad, why] : { std::pair{ broken, "loading it failed: no such file" }, { unloaded, "nothing loaded it" }, { {}, "the reference is empty" } })
        {
            checkRefused([&](Entity entity) { return animation::play(entity, bad); }, hero, std::format("Cannot play the animation: the clip {} is not loaded: {} (entity 'Hero')", bad.id(), why));
            checkRefused([&](Entity entity) { return animation::crossFade(entity, bad, 1.0f); }, hero, std::format("Cannot cross-fade the animation: the clip {} is not loaded: {} (entity 'Hero')", bad.id(), why));
            checkRefused([&](Entity entity) { return animation::playLayer(entity, bad); }, hero, std::format("Cannot play the animation layer: the clip {} is not loaded: {} (entity 'Hero')", bad.id(), why));
            // As either of the two clips around the value
            const Entity other{ registry, registry.create("Other") };
            other.add<Animator>(Animator{ .clip = clip });
            for (const auto& [entity, badAt] : { std::pair{ hero, 2.0f }, std::pair{ other, 0.0f } })
            {
                std::array around{ ClipPoint{ .clip = bad, .at = badAt }, ClipPoint{ .clip = clip, .at = 1.0f } };
                std::ranges::sort(around, {}, &ClipPoint::at);
                const float value = 0.5f * (badAt + 1.0f);
                checkRefused([&](Entity blended) { return animation::blendClips(blended, around, value, 1.0f); }, entity, std::format("Cannot blend the animation: the clip {} is not loaded: {} (entity '{}')", bad.id(), why, entity.name()));
                CHECK_FALSE(entity.get<Animator>().blendClip.id().valid());
                CHECK_FALSE(entity.get<Animator>().playing);
            }
        }
        CHECK(hero.get<Animator>().clip == clip); // As it was
        CHECK(hero.get<Animator>().time == 0.5f);
        CHECK_FALSE(hero.get<Animator>().playing);
        CHECK(hero.get<AnimationLayer>().clip == clip);
        CHECK(hero.get<AnimationLayer>().time == 0.5f);
        CHECK(hero.get<AnimationLayer>().level == 0.5f);
        CHECK_FALSE(hero.get<AnimationLayer>().playing);
        checkRefused([](Entity entity) { return animation::blendClips(entity, {}, 1.0f, 1.0f); }, hero, "Cannot blend the animation: there are no points to blend between (entity 'Hero')");

        const LogCapture log; // A clip still loading is no failure, nor is a bad one at a point the value is not near
        CHECK(animation::play(hero, pendingClip(107)));
        CHECK(animation::crossFade(hero, pendingClip(108), 1.0f));
        CHECK(animation::playLayer(hero, pendingClip(109)));
        const std::array far{ ClipPoint{ .clip = pendingClip(110), .at = 0.0f }, ClipPoint{ .clip = pendingClip(111), .at = 1.0f }, ClipPoint{ .clip = broken, .at = 2.0f } };
        CHECK(animation::blendClips(hero, far, 0.5f, 1.0f));
        CHECK(log.warnings.empty());
    }

    TEST_CASE("Animator played with another clip plays that from its start")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.5f);
        REQUIRE(animation::play(Entity{ fixture.registry(), root }, makeClip({ translation("hip", { 0.0f, 3.0f, 0.0f }, { 0.0f, 5.0f, 0.0f }, 2.0f) }, 102)));
        CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.0f));
        fixture.run(1, 1.0f);
        CHECK(near(fixture.joint(root, 0).location, { 0.0f, 4.0f, 0.0f }));
    }

    TEST_CASE("Animator played with a clip that drives fewer joints leaves the others at their bind pose")
    {
        Fixture fixture;
        // The walk drives the hip and the spine
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.5f);
        REQUIRE(near(fixture.joint(root, 1).rotation, aroundZ(45.0f)));

        REQUIRE(animation::play(Entity{ fixture.registry(), root }, makeClip({ translation("hip", { 0.0f, 3.0f, 1.0f }, { 0.0f, 5.0f, 1.0f }) }, 102)));
        fixture.run(1, 0.5f);
        CHECK(near(fixture.joint(root, 0).location, { 0.0f, 4.0f, 1.0f }));
        CHECK(near(fixture.joint(root, 1).location, { 0.0f, 0.0f, 0.5f }));
        CHECK(near(fixture.joint(root, 1).rotation, math::Quat::identity()));
    }

    TEST_CASE("Animator leaves out a channel with no target and warns once")
    {
        LogCapture capture;
        Fixture fixture;
        const auto root = fixture.addCharacter(makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 1.0f }), translation("tail", { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }) }));
        fixture.world.begin();
        fixture.run(2, 0.25f);

        // The other channels still play
        CHECK(near(fixture.joint(root, 0).location, { 1.0f, 0.0f, 1.0f }));
        const auto tail = std::ranges::count_if(capture.warnings, [](const std::string& text) { return text.contains("'tail'"); });
        CHECK(tail == 1);
        // A change of the hierarchy binds the clip again, without warning again
        const auto extra = fixture.registry().create("Extra");
        REQUIRE(fixture.registry().setParent(extra, root));
        fixture.run(1, 0.25f);
        CHECK(std::ranges::count_if(capture.warnings, [](const std::string& text) { return text.contains("'tail'"); }) == 1);
    }

    TEST_CASE("Animator on a holder whose instance is pending waits for its entities without warning")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto holder = registry.create("BoxAnimated");
        registry.add<PendingInstance>(holder);
        registry.add<Animator>(holder, Animator{ .clip = makeClip({ translation("Node_0", { 0.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 0.0f }) }) });
        fixture.world.begin();
        fixture.run(1, 0.25f);

        CHECK(capture.warnings.empty());
        CHECK(registry.get<Animator>(holder).time == doctest::Approx(0.25f));
        CHECK(near(registry.get<Transform>(holder).location, { 0.0f, 0.0f, 0.0f }));

        // The instance is placed: the tag comes off and its entities arrive
        registry.remove<PendingInstance>(holder);
        const auto node = registry.create("Node_0");
        REQUIRE(registry.setParent(node, holder));
        fixture.run(1, 0.25f);
        CHECK(capture.warnings.empty());
        CHECK(near(registry.get<Transform>(node).location, { 2.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("Animator above a holder whose instance is pending waits for its entities without warning")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto root = registry.create("Character");
        registry.add<Animator>(root, Animator{ .clip = makeClip({ translation("Node_0", { 0.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 0.0f }) }) });
        const auto holder = registry.create("Model");
        REQUIRE(registry.setParent(holder, root));
        registry.add<PendingInstance>(holder);
        fixture.world.begin();
        fixture.run(2, 0.25f);
        CHECK(capture.warnings.empty());
        CHECK(registry.get<Animator>(root).time == doctest::Approx(0.5f));

        registry.remove<PendingInstance>(holder);
        const auto node = registry.create("Node_0");
        REQUIRE(registry.setParent(node, holder));
        fixture.run(1, 0.25f);
        CHECK(capture.warnings.empty());
        CHECK(near(registry.get<Transform>(node).location, { 3.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("Animator already bound waits for an instance pending below it without warning")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.25f);

        // A script spawns a model still loading below the character and plays a clip that animates it
        const auto holder = registry.create("Weapon");
        registry.add<PendingInstance>(holder);
        REQUIRE(registry.setParent(holder, root));
        REQUIRE(animation::play(Entity{ registry, root }, makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 1.0f }), translation("Node_0", { 0.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 0.0f }) }, 101)));
        fixture.run(1, 0.25f);
        CHECK(capture.warnings.empty());

        registry.remove<PendingInstance>(holder);
        const auto node = registry.create("Node_0");
        REQUIRE(registry.setParent(node, holder));
        fixture.run(1, 0.25f);
        CHECK(capture.warnings.empty());
        CHECK(near(registry.get<Transform>(node).location, { 2.0f, 0.0f, 0.0f }));
        CHECK(near(fixture.joint(root, 0).location, { 1.0f, 0.0f, 1.0f }));
    }

    TEST_CASE("Animator waiting for an instance pending below it keeps animating the joints it has")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.25f);

        // A script spawns a model still loading below the character and plays a clip that animates the hip and it
        const auto holder = registry.create("Weapon");
        registry.add<PendingInstance>(holder);
        REQUIRE(registry.setParent(holder, root));
        REQUIRE(animation::play(Entity{ registry, root }, makeClip({ translation("hip", { 0.0f, 1.0f, 1.0f }, { 0.0f, 3.0f, 1.0f }), translation("Node_0", { 0.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 0.0f }) }, 101)));
        fixture.run(1, 0.25f);
        CHECK(near(fixture.joint(root, 0).location, { 0.0f, 1.5f, 1.0f }));
        fixture.run(1, 0.25f);
        CHECK(near(fixture.joint(root, 0).location, { 0.0f, 2.0f, 1.0f }));
        CHECK(capture.warnings.empty());

        // The instance is placed: its entity joins the clip's targets
        registry.remove<PendingInstance>(holder);
        const auto node = registry.create("Node_0");
        REQUIRE(registry.setParent(node, holder));
        fixture.run(1, 0.25f);
        CHECK(capture.warnings.empty());
        CHECK(near(registry.get<Transform>(node).location, { 3.0f, 0.0f, 0.0f }));
        CHECK(near(fixture.joint(root, 0).location, { 0.0f, 2.5f, 1.0f }));
    }

    TEST_CASE("Animator binds a Pose added later")
    {
        Fixture fixture;
        const auto root = fixture.registry().create("Root");
        fixture.registry().add<Animator>(root, Animator{ .clip = walkClip() });
        fixture.world.begin();
        fixture.run(1, 0.25f);
        fixture.registry().add<Pose>(root, Pose{ .skeleton = makeSkeleton() });
        fixture.run(1, 0.25f);
        CHECK(near(fixture.joint(root, 0).location, { 1.0f, 0.0f, 1.0f }));
    }

    TEST_CASE("Animator keeps whether it plays across a save game's snapshot")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.world.begin();
        fixture.run(1, 0.25f);
        REQUIRE(animation::stop(Entity{ fixture.registry(), root }));
        fixture.world.snapshotSystems();
        CHECK(fixture.registry().get<Animator>(root).stateSet);

        // A world restored from the snapshot begins with its saved state, not playOnBegin
        fixture.world.begin();
        CHECK_FALSE(fixture.registry().get<Animator>(root).playing);
        CHECK_FALSE(fixture.registry().get<Animator>(root).stateSet);
        CHECK(fixture.registry().get<Animator>(root).time == doctest::Approx(0.25f));
    }

    TEST_CASE("Animator keeps its time and whether it plays through a save game")
    {
        // One object per asset ID, as the asset library shares them
        const auto walk = walkClip();
        const auto run = makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 0.0f, 4.0f, 1.0f }), rotation("spine", aroundZ(0.0f), aroundZ(-90.0f)) }, 101);
        const auto skeleton = makeSkeleton();
        const std::array clips{ walk, run };
        const std::array skeletons{ skeleton };

        Fixture original;
        const auto playing = original.addCharacter(walk);
        const auto stopped = original.addCharacter(walk);
        for (const auto root : { playing, stopped })
            original.registry().get<Pose>(root).skeleton = skeleton;
        original.world.begin();
        original.run(1, 0.25f);
        REQUIRE(animation::stop(Entity{ original.registry(), stopped }));
        original.run(2, 0.25f);

        Fixture restored;
        const auto copyOf = [&](world::Entity entity) {
            const auto copy = restored.registry().find(original.registry().get<StableId>(entity));
            REQUIRE(copy);
            return copy;
        };
        // Both worlds go on; the original isn't begun again, though its snapshot set its Animators' stateSet
        const auto runBoth = [&](int frames) {
            original.run(frames, 0.25f);
            restored.run(frames, 0.25f);
        };
        const auto checkSamePose = [&](world::Entity entity) {
            const auto& expected = original.registry().get<Pose>(entity).matrices;
            const auto& actual = restored.registry().get<Pose>(copyOf(entity)).matrices;
            REQUIRE(actual.size() == expected.size());
            REQUIRE_FALSE(actual.empty());
            for (std::size_t joint = 0; joint < expected.size(); ++joint)
                CHECK(near(actual[joint], expected[joint]));
        };

        SUBCASE("a playing and a stopped Animator")
        {
            saveAndRestore(original.world, restored.world, clips, skeletons);
            restored.world.begin();
            for (const auto root : { playing, stopped })
            {
                const auto& saved = original.registry().get<Animator>(root);
                const auto& animator = restored.registry().get<Animator>(copyOf(root));
                CHECK(animator.time == doctest::Approx(saved.time));
                CHECK(animator.playing == saved.playing);
                CHECK_FALSE(animator.stateSet);
            }
            CHECK(restored.registry().get<Animator>(copyOf(playing)).time == doctest::Approx(0.75f));
            CHECK(restored.registry().get<Animator>(copyOf(playing)).playing);
            CHECK(restored.registry().get<Animator>(copyOf(stopped)).time == doctest::Approx(0.25f));
            CHECK_FALSE(restored.registry().get<Animator>(copyOf(stopped)).playing);

            runBoth(2);
            CHECK(restored.registry().get<Animator>(copyOf(playing)).time == doctest::Approx(original.registry().get<Animator>(playing).time));
            checkSamePose(playing);
            checkSamePose(stopped);
        }
        SUBCASE("an Animator in a cross-fade restores at the clip it fades to")
        {
            REQUIRE(animation::crossFade(Entity{ original.registry(), playing }, run, 1.0f));
            original.run(1, 0.25f);
            REQUIRE(original.registry().get<Animator>(playing).fadeFrom);
            saveAndRestore(original.world, restored.world, clips, skeletons);
            restored.world.begin();

            const auto& animator = restored.registry().get<Animator>(copyOf(playing));
            CHECK(animator.clip == run);
            CHECK(animator.clip.slot() == run.slot());
            CHECK(animator.time == doctest::Approx(0.25f));
            CHECK(animator.playing);
            CHECK_FALSE(animator.fadeFrom);

            // Once the original's fade has ended, both play the clip it faded to at the same time
            runBoth(4);
            CHECK_FALSE(original.registry().get<Animator>(playing).fadeFrom);
            CHECK(restored.registry().get<Animator>(copyOf(playing)).time == doctest::Approx(original.registry().get<Animator>(playing).time));
            checkSamePose(playing);
        }
    }

    TEST_CASE("Animator blend keeps its two clips, the share and the time through a save game")
    {
        const std::array clips{ slowWalk(), longRun() };
        const auto skeleton = makeSkeleton();
        Fixture original;
        const auto root = original.addBlend(clips[0], clips[1], 0.25f);
        original.registry().get<Pose>(root).skeleton = skeleton;
        original.world.begin();
        original.run(1, 0.5f);

        Fixture restored;
        saveAndRestore(original.world, restored.world, clips, std::array{ skeleton });
        restored.world.begin();
        const auto copy = restored.registry().find(original.registry().get<StableId>(root));
        REQUIRE(copy);
        const auto& saved = original.registry().get<Animator>(root);
        const auto& animator = restored.registry().get<Animator>(copy);
        CHECK(animator.clip == clips[0]);
        CHECK(animator.blendClip == clips[1]);
        CHECK(animator.blend == doctest::Approx(0.25f));
        // A cycle takes 1.25 s
        CHECK(animator.time == doctest::Approx(0.4f));
        for (int frame = 0; frame < 4; ++frame)
        {
            original.run(1, 0.25f);
            restored.run(1, 0.25f);
            CHECK(animator.time == doctest::Approx(saved.time));
            CHECK(restored.hipX(copy) == doctest::Approx(original.hipX(root)));
        }
    }

    TEST_CASE("Animator played backwards and saved while its clip loads plays from the clip's end once it has loaded")
    {
        const std::vector<AnimationChannel> channels{ translation("hip", { 5.0f, 0.0f, 1.0f }, { 7.0f, 0.0f, 1.0f }) };
        const std::array clips{ pendingClip(104) };
        const std::array skeletons{ makeSkeleton() };
        Fixture original;
        const auto root = original.addCharacter(clips[0], false);
        auto& saved = original.registry().get<Animator>(root);
        original.registry().get<Pose>(root).skeleton = skeletons[0];
        saved.speed = -1.0f;
        original.world.begin();

        Fixture restored;
        const auto restore = [&]() -> Animator& {
            saveAndRestore(original.world, restored.world, clips, skeletons);
            restored.world.begin();
            const auto copy = restored.registry().find(original.registry().get<StableId>(root));
            REQUIRE(copy);
            return restored.registry().get<Animator>(copy);
        };

        SUBCASE("saved while the clip loads")
        {
            original.run(1, 0.25f);
            REQUIRE(saved.startPending);
            const auto& animator = restore();
            restored.run(2, 0.25f);
            CHECK(animator.playing);
            load(clips[0], channels);
            for (const float time : { 0.75f, 0.5f, 0.25f })
            {
                CAPTURE(time);
                original.run(1, 0.25f);
                restored.run(1, 0.25f);
                CHECK(saved.time == doctest::Approx(time));
                CHECK(animator.time == doctest::Approx(time));
                CHECK(animator.playing);
            }
            restored.run(1, 0.25f);
            CHECK(animator.time == doctest::Approx(0.0f));
            CHECK_FALSE(animator.playing);
        }
        SUBCASE("saved half-way through the clip")
        {
            load(clips[0], channels);
            original.run(2, 0.25f);
            REQUIRE(saved.time == doctest::Approx(0.5f));
            const auto& animator = restore();
            restored.run(1, 0.25f);
            CHECK(animator.time == doctest::Approx(0.25f));
            CHECK(animator.playing);
        }
        SUBCASE("saved at the clip's start, where it has ended")
        {
            load(clips[0], channels);
            original.run(4, 0.25f);
            REQUIRE_FALSE(saved.playing);
            const auto& animator = restore();
            restored.run(2, 0.25f);
            CHECK(animator.time == doctest::Approx(0.0f));
            CHECK_FALSE(animator.playing);
        }
    }

    TEST_CASE("Animator blend keeps the time a save game holds while its clip loads after the blendClip")
    {
        // A clip of 4 s, which still loads in the restored world, and a blendClip of 2 s
        const std::vector<AnimationChannel> channels{ translation("hip", { 0.0f, 0.0f, 1.0f }, { 8.0f, 0.0f, 1.0f }, 4.0f) };
        const auto run = longRun();
        const auto pendingLong = pendingClip(112);
        const auto skeleton = makeSkeleton();
        Fixture original;
        Fixture restored;
        const auto add = [&](const assets::AssetRef<AnimationClip>& clip, float speed) {
            const auto root = original.addBlend(clip, run, 0.0f, false);
            original.registry().get<Pose>(root).skeleton = skeleton;
            original.registry().get<Animator>(root).speed = speed;
            original.world.begin();
            return root;
        };
        const auto restore = [&](world::Entity root) -> Animator& {
            saveAndRestore(original.world, restored.world, std::array{ pendingLong, run }, std::array{ skeleton });
            restored.world.begin();
            const auto copy = restored.registry().find(original.registry().get<StableId>(root));
            REQUIRE(copy);
            return restored.registry().get<Animator>(copy);
        };

        SUBCASE("forwards, past the length of the blendClip")
        {
            const auto root = add(makeClip(channels, 112), 1.0f);
            original.run(1, 3.0f);
            const auto& animator = restore(root);
            // Paused, so that only a start would move it
            restored.run(2, 0.25f, world::UpdateMode::Edit);
            CHECK(animator.time == doctest::Approx(3.0f));
            CHECK(animator.playing);
            load(pendingLong, channels);
            restored.run(1, 0.25f);
            CHECK(animator.time == doctest::Approx(3.25f));
            CHECK(animator.playing);
        }
        SUBCASE("forwards, in seconds into the blendClip and past the length of the clip")
        {
            const auto root = add(pendingLong, 1.0f);
            original.run(1, 1.5f);
            REQUIRE(original.registry().get<Animator>(root).time == doctest::Approx(1.5f));
            // The clip, of 1 s here, is there as the restored world begins
            load(pendingLong, { translation("hip", { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 1.0f }) });
            const auto& animator = restore(root);
            restored.run(2, 0.25f, world::UpdateMode::Edit);
            CHECK(animator.time == doctest::Approx(1.5f));
            CHECK(animator.playing);
        }
        SUBCASE("backwards, in seconds into the blendClip")
        {
            const auto root = add(pendingLong, -1.0f);
            original.run(2, 0.25f);
            REQUIRE(original.registry().get<Animator>(root).time == doctest::Approx(1.5f));
            const auto& animator = restore(root);
            restored.run(2, 0.25f, world::UpdateMode::Edit);
            CHECK(animator.time == doctest::Approx(1.5f));
            restored.run(1, 0.25f);
            CHECK(animator.time == doctest::Approx(1.25f));
            CHECK(animator.playing);
            // Goes on at the same share of the clip
            load(pendingLong, channels);
            restored.run(1, 0.25f);
            CHECK(animator.time == doctest::Approx(2.25f));
            CHECK(animator.playing);
        }
    }

    TEST_CASE("Animator added to a playing world starts by playOnBegin")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        // A character a script spawns: its Animator added whole, after its Pose
        const auto spawn = [&](Animator animator) {
            const auto root = registry.create("Character");
            registry.add<Pose>(root, Pose{ .skeleton = makeSkeleton() });
            registry.add<Animator>(root, std::move(animator));
            return root;
        };

        SUBCASE("by playOnBegin, unless stopped before the next update")
        {
            fixture.world.begin();
            fixture.run(1, 0.25f);
            const auto starting = spawn(Animator{ .clip = walkClip() });
            const auto waiting = spawn(Animator{ .clip = walkClip(), .playOnBegin = false });
            const auto stopped = spawn(Animator{ .clip = walkClip() });
            REQUIRE(animation::stop(Entity{ registry, stopped }));
            fixture.run(2, 0.25f);

            CHECK(registry.get<Animator>(starting).playing);
            CHECK(registry.get<Animator>(starting).time == doctest::Approx(0.5f));
            CHECK(near(fixture.joint(starting, 0).location, { 1.0f, 0.0f, 1.0f }));
            for (const auto still : { waiting, stopped })
            {
                CHECK_FALSE(registry.get<Animator>(still).playing);
                CHECK(registry.get<Animator>(still).time == doctest::Approx(0.0f));
                CHECK(near(fixture.joint(still, 0).location, { 0.0f, 0.0f, 1.0f }));
            }
        }
        SUBCASE("a backwards one-shot from its clip's end")
        {
            fixture.world.begin();
            fixture.run(1, 0.25f);
            const auto root = spawn(Animator{ .clip = walkClip(), .speed = -1.0f, .loop = false });
            fixture.run(1, 0.25f);
            CHECK(registry.get<Animator>(root).playing);
            CHECK(registry.get<Animator>(root).time == doctest::Approx(0.75f));
            CHECK(near(fixture.joint(root, 0).location, { 1.5f, 0.0f, 1.0f }));
        }
        SUBCASE("in a paused play world, advancing once it resumes")
        {
            fixture.world.begin();
            // A paused play world is updated in edit mode
            fixture.run(1, 0.25f, world::UpdateMode::Edit);
            const auto root = spawn(Animator{ .clip = walkClip() });
            fixture.run(1, 0.25f, world::UpdateMode::Edit);
            CHECK(registry.get<Animator>(root).playing);
            CHECK(registry.get<Animator>(root).time == doctest::Approx(0.0f));
            fixture.run(1, 0.25f);
            CHECK(registry.get<Animator>(root).time == doctest::Approx(0.25f));
        }
        SUBCASE("not in a world begun in edit mode")
        {
            fixture.world.begin(world::UpdateMode::Edit);
            fixture.run(1, 0.25f, world::UpdateMode::Edit);
            const auto root = spawn(Animator{ .clip = walkClip() });
            fixture.run(2, 0.25f, world::UpdateMode::Edit);
            CHECK_FALSE(registry.get<Animator>(root).playing);
        }
    }

    TEST_CASE("AnimationLayer moves its joint and those below it and leaves every other joint as it is")
    {
        Fixture fixture;
        const auto plain = fixture.addBody("Plain");
        const auto layered = fixture.addBody("Layered");
        fixture.registry().add<AnimationLayer>(layered, AnimationLayer{ .joint = "spine", .loop = true, .fadeIn = 0.0f });
        fixture.world.begin();
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), layered }, holdAt(5.0f, { "hip", "leg", "spine", "head" }, 130)));
        fixture.run(1, 0.25f);

        for (const std::size_t joint : { 0, 1 })
        {
            CHECK(fixture.joint(plain, joint).location.x == doctest::Approx(0.25f));
            CHECK(fixture.joint(layered, joint).location == fixture.joint(plain, joint).location);
        }
        for (const std::size_t joint : { 2, 3 })
        {
            CHECK(fixture.joint(plain, joint).location.x == doctest::Approx(0.25f));
            CHECK(fixture.joint(layered, joint).location.x == doctest::Approx(5.0f));
        }

        // Another joint, or none for all of them, counts from the next update
        fixture.layer(layered).joint = "head";
        fixture.run(1, 0.25f);
        CHECK(fixture.joint(layered, 2).location.x == doctest::Approx(0.5f));
        CHECK(fixture.joint(layered, 3).location.x == doctest::Approx(5.0f));
        fixture.layer(layered).joint.clear();
        fixture.run(1, 0.125f);
        for (std::size_t joint = 0; joint < 4; ++joint)
            CHECK(fixture.joint(layered, joint).location.x == doctest::Approx(5.0f));
    }

    TEST_CASE("AnimationLayer plays a clip once: it fades in, fades out by its end and leaves the Animator's pose")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .fadeIn = 0.25f, .fadeOut = 0.5f });
        fixture.world.begin();
        fixture.run(1, 0.125f);
        CHECK(fixture.spineX(root) == 0.0f);

        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, holdAt(8.0f, { "spine" }, 130)));
        for (const float level : { 0.5f, 1.0f, 1.0f, 1.0f, 0.75f, 0.5f, 0.25f })
        {
            fixture.run(1, 0.125f);
            CHECK(fixture.layer(root).level == doctest::Approx(level));
            CHECK(fixture.layer(root).playing);
            CHECK(fixture.spineX(root) == doctest::Approx(8.0f * level));
        }
        for (int frame = 0; frame < 2; ++frame)
        {
            fixture.run(1, 0.125f);
            CHECK(fixture.layer(root).level == 0.0f);
            CHECK_FALSE(fixture.layer(root).playing);
            CHECK(fixture.layer(root).time == 1.0f);
            CHECK(fixture.spineX(root) == 0.0f);
        }

        // It plays again from its start
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, fixture.layer(root).clip));
        fixture.run(1, 0.125f);
        CHECK(fixture.layer(root).time == doctest::Approx(0.125f));
        CHECK(fixture.spineX(root) == doctest::Approx(4.0f));
    }

    TEST_CASE("AnimationLayer plays a clip once backwards from its end")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .speed = -2.0f, .fadeIn = 0.0f, .fadeOut = 0.25f });
        fixture.world.begin();
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, makeClip({ translation("spine", { 0.0f, 0.0f, 0.0f }, { 8.0f, 0.0f, 0.0f }) }, 130)));
        fixture.run(1, 0.125f);
        CHECK(fixture.layer(root).time == doctest::Approx(0.75f));
        CHECK(fixture.spineX(root) == doctest::Approx(6.0f));
        // 0.125 s before its end, half of the fade is left
        fixture.run(2, 0.125f);
        CHECK(fixture.layer(root).level == doctest::Approx(0.5f));
        CHECK(fixture.spineX(root) == doctest::Approx(1.0f));
        fixture.run(1, 0.125f);
        CHECK_FALSE(fixture.layer(root).playing);
        CHECK(fixture.layer(root).level == 0.0f);
    }

    TEST_CASE("AnimationLayer blends the properties its clip drives by its level times its weight")
    {
        Fixture fixture;
        const auto root = fixture.addBody();
        fixture.registry().add<AnimationLayer>(root, AnimationLayer{ .clip = makeClip({ rotation("spine", aroundZ(80.0f), aroundZ(80.0f)) }, 130), .loop = true, .playOnBegin = true, .weight = 0.5f, .fadeIn = 1.0f });
        fixture.world.begin();
        fixture.run(1, 0.5f);
        CHECK(near(fixture.joint(root, 2).rotation, aroundZ(20.0f)));
        // The translation is the Animator's
        CHECK(fixture.spineX(root) == doctest::Approx(0.5f));
        fixture.run(1, 0.5f);
        CHECK(near(fixture.joint(root, 2).rotation, aroundZ(40.0f)));
        // A weight outside counts as the nearer end
        fixture.layer(root).weight = 3.0f;
        fixture.run(1, 0.25f);
        CHECK(near(fixture.joint(root, 2).rotation, aroundZ(80.0f)));
    }

    TEST_CASE("AnimationLayer that loops and is stopped fades out while its clip plays on")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .loop = true, .fadeIn = 0.0f, .fadeOut = 0.5f });
        fixture.world.begin();
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, makeClip({ translation("spine", { 0.0f, 0.0f, 0.0f }, { 8.0f, 0.0f, 0.0f }) }, 130)));
        fixture.run(7, 0.125f);
        CHECK(fixture.layer(root).level == 1.0f);
        CHECK(fixture.spineX(root) == doctest::Approx(7.0f));

        REQUIRE(animation::stopLayer(Entity{ fixture.registry(), root }));
        CHECK_FALSE(fixture.layer(root).playing);
        // Over the clip's end
        fixture.run(2, 0.125f);
        CHECK(fixture.layer(root).level == doctest::Approx(0.5f));
        CHECK(fixture.layer(root).time == doctest::Approx(0.125f));
        CHECK(fixture.spineX(root) == doctest::Approx(0.5f));
        fixture.run(2, 0.125f);
        CHECK(fixture.layer(root).level == 0.0f);
        CHECK(fixture.spineX(root) == 0.0f);
        // Then its clip stands
        fixture.run(1, 0.125f);
        CHECK(fixture.layer(root).time == doctest::Approx(0.375f));
    }

    TEST_CASE("AnimationLayer of a clip shorter than its fades turns around before it is fully in")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .fadeIn = 1.0f, .fadeOut = 1.0f });
        fixture.world.begin();
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, holdAt(1.0f, { "spine" }, 130)));
        for (const float level : { 0.25f, 0.5f, 0.25f, 0.0f })
        {
            fixture.run(1, 0.25f);
            CHECK(fixture.layer(root).level == doctest::Approx(level));
        }
        CHECK_FALSE(fixture.layer(root).playing);
    }

    TEST_CASE("AnimationLayer of a clip of no length shows when it loops")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .loop = true, .fadeIn = 0.5f });
        fixture.world.begin();
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, holdAt(4.0f, { "spine" }, 130, 0.0f)));
        fixture.run(1, 0.25f);
        CHECK(fixture.spineX(root) == doctest::Approx(2.0f));
        fixture.run(3, 0.25f);
        CHECK(fixture.spineX(root) == doctest::Approx(4.0f));
    }

    TEST_CASE("AnimationLayer given a clip while it plays starts it at once and keeps its level")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .fadeIn = 0.5f, .fadeOut = 0.5f });
        fixture.world.begin();
        const auto shot = holdAt(8.0f, { "spine" }, 130, 2.0f);
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, shot));
        fixture.run(3, 0.25f);
        REQUIRE(fixture.layer(root).level == 1.0f);

        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, shot));
        CHECK(fixture.layer(root).time == 0.0f);
        fixture.run(1, 0.25f);
        CHECK(fixture.layer(root).time == doctest::Approx(0.25f));
        CHECK(fixture.layer(root).level == 1.0f);

        // A clip shorter than its fade-out takes the level down evenly from where it was
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, holdAt(8.0f, { "spine" }, 131, 0.25f)));
        fixture.run(1, 0.0625f);
        CHECK(fixture.layer(root).level == doctest::Approx(0.75f));
        fixture.run(1, 0.0625f);
        CHECK(fixture.layer(root).level == doctest::Approx(0.5f));
        fixture.run(2, 0.0625f);
        CHECK(fixture.layer(root).level == 0.0f);
        CHECK_FALSE(fixture.layer(root).playing);
    }

    TEST_CASE("AnimationLayer adds nothing while its clip loads and fades in once it has loaded")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .loop = true, .fadeIn = 0.5f });
        fixture.world.begin();
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, holdAt(4.0f, { "spine" }, 130)));
        fixture.run(2, 0.25f);
        REQUIRE(fixture.spineX(root) == doctest::Approx(4.0f));

        const auto pending = pendingClip(131);
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, pending));
        fixture.run(2, 0.25f);
        CHECK(fixture.spineX(root) == 0.0f);
        CHECK(fixture.layer(root).level == 0.0f);
        CHECK(fixture.layer(root).time == 0.0f);

        load(pending, { translation("spine", { 8.0f, 0.0f, 0.0f }, { 8.0f, 0.0f, 0.0f }) });
        fixture.run(1, 0.25f);
        CHECK(fixture.layer(root).time == doctest::Approx(0.25f));
        CHECK(fixture.spineX(root) == doctest::Approx(4.0f));
    }

    TEST_CASE("AnimationLayer over another on the same Pose applies after the one above it")
    {
        // In either order of creation, so neither passes by the registry's order
        for (const bool parentFirst : { true, false })
        {
            CAPTURE(parentFirst);
            Fixture fixture;
            auto& registry = fixture.registry();
            const auto pose = fixture.addBody();
            const auto holder = registry.create("Holder");
            REQUIRE(registry.setParent(pose, holder));
            const auto addTo = [&](world::Entity entity, assets::AssetRef<AnimationClip> clip) {
                registry.add<AnimationLayer>(entity, AnimationLayer{ .clip = std::move(clip), .loop = true, .playOnBegin = true, .fadeIn = 0.0f });
            };
            const auto above = holdAt(3.0f, { "spine", "head" }, 130);
            const auto nearer = holdAt(7.0f, { "head" }, 131);
            if (parentFirst)
                addTo(holder, above);
            addTo(pose, nearer);
            if (!parentFirst)
                addTo(holder, above);
            fixture.world.begin();
            fixture.run(1, 0.25f);
            CHECK(fixture.joint(pose, 2).location.x == doctest::Approx(3.0f));
            CHECK(fixture.joint(pose, 3).location.x == doctest::Approx(7.0f));

            // The nearer one blends over what the one above wrote
            registry.get<AnimationLayer>(pose).weight = 0.5f;
            fixture.run(1, 0.25f);
            CHECK(fixture.joint(pose, 3).location.x == doctest::Approx(5.0f));
        }
    }

    TEST_CASE("AnimationLayer on an unknown joint moves nothing and warns once")
    {
        LogCapture capture;
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .loop = true, .fadeIn = 0.0f });
        fixture.layer(root).joint = "tail";
        fixture.world.begin();
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, holdAt(4.0f, { "spine", "tail" }, 130)));
        fixture.run(2, 0.25f);
        CHECK(fixture.spineX(root) == 0.0f);
        // A change of the hierarchy binds the clip again, without warning again
        const auto extra = fixture.registry().create("Extra");
        REQUIRE(fixture.registry().setParent(extra, root));
        fixture.run(1, 0.25f);
        REQUIRE(capture.warnings.size() == 1);
        CHECK(capture.warnings[0].contains("'tail'"));
    }

    TEST_CASE("AnimationLayer waits for an instance or a skeleton below it without warning about its joint")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto holder = registry.create("Holder");
        registry.add<PendingInstance>(holder);
        registry.add<AnimationLayer>(holder, AnimationLayer{ .clip = makeClip({ translation("spine", { 4.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 0.0f }) }, 130), .joint = "spine", .loop = true, .playOnBegin = true, .fadeIn = 0.0f });
        fixture.world.begin();
        fixture.run(2, 0.25f);

        // The instance is placed, its skeleton still loading
        registry.remove<PendingInstance>(holder);
        const auto skeleton = pendingSkeleton(5);
        const auto pose = registry.create("Pose");
        registry.add<Pose>(pose, Pose{ .skeleton = skeleton });
        REQUIRE(registry.setParent(pose, holder));
        fixture.run(2, 0.25f);

        loadSkeleton(skeleton);
        fixture.run(1, 0.25f);
        CHECK(near(fixture.joint(pose, 1).location, { 4.0f, 0.0f, 0.0f }));
        CHECK(capture.warnings.empty());
    }

    TEST_CASE("AnimationLayer leaves out a channel that names an entity and warns once")
    {
        LogCapture capture;
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .loop = true, .fadeIn = 0.0f });
        const auto prop = fixture.registry().create("prop");
        REQUIRE(fixture.registry().setParent(prop, root));
        fixture.world.begin();
        // The leg is a joint the layer doesn't play on, which is no reason to warn
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, holdAt(4.0f, { "spine", "leg", "prop" }, 130)));
        fixture.run(2, 0.25f);
        const auto extra = fixture.registry().create("Extra");
        REQUIRE(fixture.registry().setParent(extra, root));
        fixture.run(1, 0.25f);
        CHECK(fixture.spineX(root) == doctest::Approx(4.0f));
        CHECK(near(fixture.registry().get<Transform>(prop).location, { 0.0f, 0.0f, 0.0f }));
        REQUIRE(capture.warnings.size() == 1);
        CHECK(capture.warnings[0].contains("'prop'"));
    }

    TEST_CASE("AnimationLayer moves a JointAttachment on its joint in the same update")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .loop = true, .fadeIn = 0.0f });
        const auto sword = fixture.addAttachment(root, "Sword", "head");
        fixture.world.begin();
        fixture.run(1, 0.25f);
        CHECK(near(fixture.registry().get<Transform>(sword).location, { 0.0f, 0.0f, 0.0f }));
        REQUIRE(animation::playLayer(Entity{ fixture.registry(), root }, holdAt(4.0f, { "spine" }, 130)));
        fixture.run(1, 0.25f);
        CHECK(near(fixture.registry().get<Transform>(sword).location, { 4.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("AnimationLayer adds nothing in the editor's world and holds its level in a pause")
    {
        Fixture fixture;
        const auto root = fixture.addLayered(AnimationLayer{ .clip = holdAt(4.0f, { "spine" }, 130), .loop = true, .playOnBegin = true, .fadeIn = 0.5f });
        SUBCASE("the editor's world")
        {
            fixture.world.begin(world::UpdateMode::Edit);
            fixture.run(2, 0.25f, world::UpdateMode::Edit);
            CHECK(fixture.layer(root).level == 0.0f);
            CHECK_FALSE(fixture.layer(root).playing);
            CHECK(fixture.spineX(root) == 0.0f);
        }
        SUBCASE("a paused play world")
        {
            fixture.world.begin();
            fixture.run(1, 0.25f);
            REQUIRE(fixture.spineX(root) == doctest::Approx(2.0f));
            fixture.run(3, 0.25f, world::UpdateMode::Edit);
            CHECK(fixture.layer(root).level == doctest::Approx(0.5f));
            CHECK(fixture.layer(root).time == doctest::Approx(0.25f));
            CHECK(fixture.spineX(root) == doctest::Approx(2.0f));
        }
        SUBCASE("a time scale of 0")
        {
            fixture.layer(root).fadeIn = 0.0f;
            fixture.world.begin();
            fixture.world.setTimeScale(0.0f);
            fixture.run(3, 0.25f);
            CHECK(fixture.layer(root).level == 0.0f);
            fixture.world.setTimeScale(0.5f);
            fixture.run(1, 0.25f);
            CHECK(fixture.layer(root).level == 1.0f);
            CHECK(fixture.layer(root).time == doctest::Approx(0.125f));
        }
    }

    TEST_CASE("AnimationLayer starts by playOnBegin and its functions need the component")
    {
        Fixture fixture;
        const auto clip = holdAt(4.0f, { "spine" }, 130);
        const auto waiting = fixture.addLayered(AnimationLayer{ .clip = clip });
        fixture.world.begin();
        fixture.run(1, 0.25f);
        CHECK_FALSE(fixture.layer(waiting).playing);
        CHECK(fixture.layer(waiting).time == 0.0f);

        // One added to a playing world
        const auto added = fixture.addLayered(AnimationLayer{ .clip = clip, .playOnBegin = true, .fadeIn = 0.0f });
        fixture.run(1, 0.25f);
        CHECK(fixture.layer(added).playing);
        CHECK(fixture.spineX(added) == doctest::Approx(4.0f));

        const auto without = fixture.addBody();
        CHECK_FALSE(animation::playLayer(Entity{ fixture.registry(), without }, clip));
        CHECK_FALSE(animation::stopLayer(Entity{ fixture.registry(), without }));
        CHECK_FALSE(animation::playLayer(Entity{ fixture.registry(), {} }, clip));
        CHECK_FALSE(animation::stopLayer(Entity{ fixture.registry(), {} }));
    }

    TEST_CASE("AnimationLayer goes on where it was through a save game")
    {
        const auto wave = makeClip({ translation("spine", { 0.0f, 0.0f, 0.0f }, { 8.0f, 0.0f, 0.0f }, 2.0f) }, 130);
        const auto stand = holdAt(0.0f, { "hip", "leg", "spine", "head" }, 121);
        const std::array clips{ wave, stand };
        const std::array skeletons{ makeBody() };

        Fixture original;
        const auto root = original.addLayered(AnimationLayer{ .clip = wave, .playOnBegin = true, .fadeIn = 1.0f, .fadeOut = 1.0f });
        original.registry().get<Animator>(root).clip = stand;
        original.registry().get<Pose>(root).skeleton = skeletons[0];
        original.world.begin();
        original.run(3, 0.25f);

        // While it fades in, and while it fades out after a stop
        bool stopped = false;
        SUBCASE("playing") {}
        SUBCASE("stopped")
        {
            REQUIRE(animation::stopLayer(Entity{ original.registry(), root }));
            original.run(1, 0.25f);
            stopped = true;
        }
        REQUIRE(original.layer(root).level > 0.0f);
        REQUIRE(original.layer(root).level < 1.0f);

        Fixture restored;
        saveAndRestore(original.world, restored.world, clips, skeletons);
        restored.world.begin();
        const auto copy = restored.registry().find(original.registry().get<StableId>(root));
        REQUIRE(copy);
        CHECK(restored.layer(copy).playing == !stopped);
        CHECK_FALSE(restored.layer(copy).stateSet);
        CHECK(restored.layer(copy).level == doctest::Approx(original.layer(root).level));
        for (int frame = 0; frame < 6; ++frame)
        {
            original.run(1, 0.25f);
            restored.run(1, 0.25f);
            CHECK(restored.layer(copy).time == doctest::Approx(original.layer(root).time));
            CHECK(restored.layer(copy).level == doctest::Approx(original.layer(root).level));
            CHECK(restored.spineX(copy) == doctest::Approx(original.spineX(root)));
        }
        CHECK(original.layer(root).level == 0.0f);
    }

    TEST_CASE("AnimationLayer saved while its start waits for its clip starts once the clip has loaded")
    {
        const std::array clips{ pendingClip(130), holdAt(0.0f, { "hip", "leg", "spine", "head" }, 121) };
        const std::array skeletons{ makeBody() };
        Fixture original;
        const auto root = original.addLayered(AnimationLayer{ .speed = -1.0f, .fadeIn = 0.0f });
        original.world.begin();
        REQUIRE(animation::playLayer(Entity{ original.registry(), root }, clips[0]));
        original.run(1, 0.25f);

        Fixture restored;
        saveAndRestore(original.world, restored.world, clips, skeletons);
        restored.world.begin();
        load(clips[0], { translation("spine", { 0.0f, 0.0f, 0.0f }, { 8.0f, 0.0f, 0.0f }) });
        restored.run(1, 0.25f);
        const auto copy = restored.registry().find(original.registry().get<StableId>(root));
        REQUIRE(copy);
        CHECK(restored.layer(copy).playing);
        CHECK(restored.layer(copy).time == doctest::Approx(0.75f));
        CHECK(restored.spineX(copy) == doctest::Approx(6.0f));
    }

    TEST_CASE("AnimationLayer registers with its state fields")
    {
        reflect::TypeRegistry types;
        REQUIRE(animation::registerComponents(types));
        const auto* layer = types.find("AnimationLayer");
        REQUIRE(layer);
        std::vector<std::string> fields;
        std::vector<std::string> states;
        for (const auto& field : layer->fields)
            (field.state ? states : fields).push_back(std::string{ field.name });
        CHECK(fields == std::vector<std::string>{ "clip", "joint", "speed", "loop", "playOnBegin", "weight", "fadeIn", "fadeOut" });
        CHECK(states == std::vector<std::string>{ "time", "playing", "level", "stateSet" });
    }

    TEST_CASE("JointAttachment follows its joint along a clip with an offset and no frame of lag")
    {
        Fixture fixture;
        fixture.world.addSystem<world::TransformSystem>();
        const auto root = fixture.addCharacter(walkClip());
        fixture.registry().get<Transform>(root).location = { 10.0f, 0.0f, 0.0f };
        const auto sword = fixture.registry().create("Sword");
        REQUIRE(fixture.registry().setParent(sword, root));
        const animation::JointAttachment attachment{ .joint = "spine", .location = { 1.0f, 0.0f, 0.0f }, .rotation = aroundZ(90.0f), .scale = math::Float3{ 1.0f } };
        fixture.registry().add<animation::JointAttachment>(sword, attachment);
        const auto offset = math::transformMatrix(attachment.location, attachment.rotation, attachment.scale);
        fixture.world.begin();

        for (int frame = 0; frame < 3; ++frame)
        {
            fixture.run(1, 0.25f);
            // In the same update the pose moved in, both its Transform and its global transform
            const auto& spine = fixture.registry().get<Pose>(root).matrices.at(1);
            CHECK(near(fixture.registry().get<Transform>(sword).matrix(), spine * offset));
            CHECK(near(fixture.registry().get<GlobalTransform>(sword).matrix, fixture.registry().get<Transform>(root).matrix() * spine * offset));
        }

        // At 0.75 s the hip is at x = 1.5 and the spine, half a meter above it, is turned by 67.5 degrees
        const auto& transform = fixture.registry().get<Transform>(sword);
        const float angle = math::radians(67.5f);
        CHECK(near(transform.location, { 1.5f + std::cos(angle), std::sin(angle), 1.5f }));
        CHECK(near(transform.rotation, aroundZ(157.5f)));
        CHECK(fixture.registry().has<DynamicTag>(sword));
    }

    TEST_CASE("JointAttachment below another entity follows the Pose above its parent")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        // A scaled, raised and turned holder between the Pose and the attached entity
        const auto holder = fixture.registry().create("Holder");
        const auto shield = fixture.registry().create("Shield");
        REQUIRE(fixture.registry().setParent(holder, root));
        REQUIRE(fixture.registry().setParent(shield, holder));
        fixture.registry().get<Transform>(holder) = Transform{ .location = { 0.0f, 0.0f, 3.0f }, .rotation = aroundZ(30.0f), .scale = math::Float3{ 2.0f } };
        fixture.registry().add<animation::JointAttachment>(shield, animation::JointAttachment{ .joint = "hip" });
        fixture.world.begin();
        fixture.run(2, 0.25f);

        const auto& hip = fixture.registry().get<Pose>(root).matrices.at(0);
        CHECK(near(fixture.registry().get<Transform>(holder).matrix() * fixture.registry().get<Transform>(shield).matrix(), hip));
        CHECK(near(math::Float3{ hip.column(3) }, { 1.0f, 0.0f, 1.0f }));
    }

    TEST_CASE("JointAttachment below another composes with its new Transform")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        // The child is created first, so it isn't first in the registry's order by chance
        const auto gem = fixture.registry().create("Gem");
        const auto shield = fixture.registry().create("Shield");
        REQUIRE(fixture.registry().setParent(shield, root));
        REQUIRE(fixture.registry().setParent(gem, shield));
        fixture.registry().add<animation::JointAttachment>(gem, animation::JointAttachment{ .joint = "spine" });
        fixture.registry().add<animation::JointAttachment>(shield, animation::JointAttachment{ .joint = "hip" });
        fixture.world.begin();
        fixture.run(2, 0.25f);

        const auto& spine = fixture.registry().get<Pose>(root).matrices.at(1);
        CHECK(near(fixture.registry().get<Transform>(shield).matrix() * fixture.registry().get<Transform>(gem).matrix(), spine));
    }

    TEST_CASE("JointAttachment without its joint or a Pose stays put and warns once")
    {
        LogCapture capture;
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        const auto tail = fixture.registry().create("Tail");
        REQUIRE(fixture.registry().setParent(tail, root));
        fixture.registry().get<Transform>(tail).location = { 7.0f, 0.0f, 0.0f };
        fixture.registry().add<animation::JointAttachment>(tail, animation::JointAttachment{ .joint = "tail" });
        const auto loose = fixture.registry().create("Loose");
        fixture.registry().get<Transform>(loose).location = { 0.0f, 8.0f, 0.0f };
        fixture.registry().add<animation::JointAttachment>(loose, animation::JointAttachment{ .joint = "hip" });
        fixture.world.begin();
        fixture.run(3, 0.25f);

        CHECK(near(fixture.registry().get<Transform>(tail).location, { 7.0f, 0.0f, 0.0f }));
        CHECK(near(fixture.registry().get<Transform>(loose).location, { 0.0f, 8.0f, 0.0f }));
        CHECK_FALSE(fixture.registry().has<DynamicTag>(tail));
        const auto count = [&](std::string_view text) { return std::ranges::count_if(capture.warnings, [&](const std::string& warning) { return warning.contains(text); }); };
        CHECK(count("'Tail' to the joint 'tail'") == 1);
        CHECK(count("'Loose' to the joint 'hip'") == 1);

        // Naming a joint the Pose has makes it follow
        fixture.registry().get<animation::JointAttachment>(tail).joint = "hip";
        fixture.run(1, 0.25f);
        CHECK(near(fixture.registry().get<Transform>(tail).location, fixture.joint(root, 0).location));
    }

    TEST_CASE("Animator leaves out a channel that drives an entity with a JointAttachment and warns once")
    {
        LogCapture capture;
        Fixture fixture;
        // The clip moves the hip and the sword, which follows the spine
        const auto root = fixture.addCharacter(makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 1.0f }), translation("Sword", { 0.0f, 0.0f, 0.0f }, { 5.0f, 5.0f, 5.0f }) }));
        const auto sword = fixture.registry().create("Sword");
        REQUIRE(fixture.registry().setParent(sword, root));
        fixture.registry().add<animation::JointAttachment>(sword, animation::JointAttachment{ .joint = "spine" });
        fixture.world.begin();
        fixture.run(2, 0.25f);

        // The hip's channel still plays; the sword's Transform is the attachment's
        CHECK(near(fixture.joint(root, 0).location, { 1.0f, 0.0f, 1.0f }));
        CHECK(near(fixture.registry().get<Transform>(sword).matrix(), fixture.registry().get<Pose>(root).matrices.at(1)));
        const auto count = std::ranges::count_if(capture.warnings, [](const std::string& text) { return text.contains("'Sword'") && text.contains("follows a joint"); });
        CHECK(count == 1);
    }

    TEST_CASE("JointAttachment in edit mode follows the pose the game starts with, untagged")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(makeClip({ translation("hip", { 5.0f, 0.0f, 1.0f }, { 7.0f, 0.0f, 1.0f }) }));
        const auto prop = fixture.child(root, "prop");
        fixture.registry().add<animation::JointAttachment>(prop, animation::JointAttachment{ .joint = "spine" });
        fixture.world.begin(world::UpdateMode::Edit);
        fixture.run(2, 0.1f, world::UpdateMode::Edit);

        CHECK(near(fixture.registry().get<Transform>(prop).location, { 5.0f, 0.0f, 1.5f }));
        CHECK_FALSE(fixture.registry().has<DynamicTag>(prop));
    }

    TEST_CASE("JointAttachment that is a child of a holder follows a joint of the instance's Pose")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto fox = fixture.addInstance("Fox");
        // The Animator goes on the holder, which binds the member Pose through its subtree
        registry.add<Animator>(fox.holder, Animator{ .clip = makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 1.0f }), rotation("spine", aroundZ(0.0f), aroundZ(90.0f)) }) });
        const auto hat = fixture.addAttachment(fox.holder, "Hat", "spine");
        fixture.world.begin();
        // Before an AnimationSystem has built the Pose's skeleton, its joints are unknown
        CHECK_FALSE(animation::attachedPose(Entity{ registry, hat }));

        for (int frame = 0; frame < 3; ++frame)
        {
            fixture.run(1, 0.25f);
            CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(fox.pose, 1)));
        }
        CHECK(animation::attachedPose(Entity{ registry, hat }) == fox.pose);
        // At 0.75 s the hip is at x = 1.5 in the Pose entity's space
        CHECK(near(math::Float3{ registry.get<Pose>(fox.pose).matrices.at(0).column(3) }, { 1.5f, 0.0f, 1.0f }));
        CHECK(registry.has<DynamicTag>(hat));
    }

    TEST_CASE("JointAttachment follows a Pose at or above its parent before one below it")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto character = registry.create("Character");
        registry.add<Pose>(character, Pose{ .skeleton = makeSkeleton() });
        const auto group = registry.create("Group");
        REQUIRE(registry.setParent(group, character));
        fixture.addInstance("Fox", makeSkeleton(), group);
        const auto hat = fixture.addAttachment(group, "Hat", "spine");
        fixture.world.begin();
        fixture.run(1, 0.25f);

        CHECK(animation::attachedPose(Entity{ registry, hat }) == character);
        CHECK(near(registry.get<Transform>(group).matrix() * registry.get<Transform>(hat).matrix(), registry.get<Pose>(character).matrices.at(1)));
    }

    TEST_CASE("JointAttachment follows the Pose below its parent whose skeleton names its joint")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto group = registry.create("Group");
        const auto arm = fixture.addInstance("Arm", makeOffsetSkeleton(), group);
        const auto fox = fixture.addInstance("Fox", makeSkeleton(), group);
        registry.get<Transform>(fox.holder).location = { -4.0f, 1.0f, 0.0f };
        const auto hat = fixture.addAttachment(group, "Hat", "spine");
        const auto glove = fixture.addAttachment(group, "Glove", "tip");
        const auto tail = fixture.addAttachment(group, "Tail", "tail");
        fixture.world.begin();
        fixture.run(2, 0.25f);

        CHECK(animation::attachedPose(Entity{ registry, hat }) == fox.pose);
        CHECK(animation::attachedPose(Entity{ registry, glove }) == arm.pose);
        CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(fox.pose, 1)));
        CHECK(near(world::globalFromTransforms(registry, glove).matrix, fixture.jointInWorld(arm.pose, 1)));
        // A joint no Pose below names leaves the Transform alone and warns once
        CHECK_FALSE(animation::attachedPose(Entity{ registry, tail }));
        CHECK(near(registry.get<Transform>(tail).location, {}));
        CHECK(std::ranges::count_if(capture.warnings, [](const std::string& text) { return text.contains("'Tail' to the joint 'tail'"); }) == 1);
        CHECK(capture.warnings.size() == 1);
    }

    TEST_CASE("JointAttachment follows the first of two Poses below its parent that name its joint and warns once")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto group = registry.create("Group");
        const auto first = fixture.addInstance("FoxA", makeSkeleton(), group);
        const auto second = fixture.addInstance("FoxB", makeSkeleton(), group);
        registry.get<Transform>(second.holder).location = { -4.0f, 1.0f, 0.0f };
        const auto hat = fixture.addAttachment(group, "Hat", "spine");
        fixture.world.begin();
        fixture.run(3, 0.25f);

        CHECK(animation::attachedPose(Entity{ registry, hat }) == first.pose);
        CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(first.pose, 1)));
        REQUIRE(capture.warnings.size() == 1);
        const auto& warning = capture.warnings.front();
        CHECK(warning.contains("'Hat' to the joint 'spine'"));
        CHECK(warning.contains("'FoxA pose'"));
        CHECK(warning.contains("'FoxB pose'"));
    }

    TEST_CASE("JointAttachment to a socket follows the socket's joint with the socket's offset and its own composed")
    {
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        const assets::Socket grip{ .name = "Grip", .joint = "spine", .translation = { 0.0f, 0.2f, 0.0f }, .rotation = aroundZ(45.0f), .scale = math::Float3{ 2.0f } };
        fixture.registry().get<Pose>(root).skeleton = makeSkeleton(1, { grip });
        const auto sword = fixture.registry().create("Sword");
        REQUIRE(fixture.registry().setParent(sword, root));
        const animation::JointAttachment attachment{ .joint = "", .socket = "Grip", .location = { 1.0f, 0.0f, 0.0f }, .rotation = aroundZ(90.0f), .scale = math::Float3{ 1.0f } };
        fixture.registry().add<animation::JointAttachment>(sword, attachment);
        const auto socketOffset = math::transformMatrix(grip.translation, grip.rotation, grip.scale);
        const auto offset = math::transformMatrix(attachment.location, attachment.rotation, attachment.scale);
        fixture.world.begin();

        for (int frame = 0; frame < 3; ++frame)
        {
            fixture.run(1, 0.25f);
            const auto& spine = fixture.registry().get<Pose>(root).matrices.at(1);
            CHECK(near(fixture.registry().get<Transform>(sword).matrix(), spine * socketOffset * offset));
        }
        CHECK(animation::attachedPose(Entity{ fixture.registry(), sword }) == root);
    }

    TEST_CASE("JointAttachment with a socket and a joint follows the socket")
    {
        LogCapture capture;
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        fixture.registry().get<Pose>(root).skeleton = makeSkeleton(1, { assets::Socket{ .name = "Back", .joint = "spine" } });
        const auto sword = fixture.registry().create("Sword");
        REQUIRE(fixture.registry().setParent(sword, root));
        fixture.registry().add<animation::JointAttachment>(sword, animation::JointAttachment{ .joint = "hip", .socket = "Back" });
        fixture.world.begin();
        fixture.run(2, 0.25f);

        CHECK(near(fixture.registry().get<Transform>(sword).matrix(), fixture.registry().get<Pose>(root).matrices.at(1)));
        CHECK(capture.warnings.empty());
    }

    TEST_CASE("JointAttachment to an unknown socket stays put and warns once, and follows once the skeleton has it")
    {
        LogCapture capture;
        Fixture fixture;
        const auto root = fixture.addCharacter(walkClip());
        auto skeleton = makeSkeleton(1, { assets::Socket{ .name = "Tail", .joint = "tail" } });
        fixture.registry().get<Pose>(root).skeleton = skeleton;
        const auto cape = fixture.registry().create("Cape");
        const auto tail = fixture.registry().create("Tail");
        for (const auto entity : { cape, tail })
        {
            REQUIRE(fixture.registry().setParent(entity, root));
            fixture.registry().get<Transform>(entity).location = { 7.0f, 0.0f, 0.0f };
        }
        // 'hip' would be found as a joint: a socket name never falls back to a joint of the same name
        fixture.registry().add<animation::JointAttachment>(cape, animation::JointAttachment{ .joint = "", .socket = "hip" });
        fixture.registry().add<animation::JointAttachment>(tail, animation::JointAttachment{ .joint = "", .socket = "Tail" });
        fixture.world.begin();
        fixture.run(3, 0.25f);

        CHECK(near(fixture.registry().get<Transform>(cape).location, { 7.0f, 0.0f, 0.0f }));
        CHECK(near(fixture.registry().get<Transform>(tail).location, { 7.0f, 0.0f, 0.0f }));
        const auto count = [&](std::string_view text) { return std::ranges::count_if(capture.warnings, [&](const std::string& warning) { return warning.contains(text); }); };
        CHECK(count("'Cape' to the socket 'hip' is no socket of the Pose on 'Character'") == 1);
        CHECK(count("'Tail' to the socket 'Tail' sits on the joint 'tail', which the Pose on 'Character' has not") == 1);
        CHECK(capture.warnings.size() == 2);

        // A socket added to the loaded skeleton in place (as the editor's skeleton editor does) shows on the next update
        skeleton.get()->sockets.push_back(assets::Socket{ .name = "hip", .joint = "hip" });
        fixture.run(1, 0.25f);
        CHECK(near(fixture.registry().get<Transform>(cape).matrix(), fixture.registry().get<Pose>(root).matrices.at(0)));
        CHECK(capture.warnings.size() == 2);
    }

    TEST_CASE("JointAttachment follows the Pose below its parent whose skeleton has its socket")
    {
        LogCapture capture; // Naming 'spine' instead finds it in both Poses
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto group = registry.create("Group");
        const auto plain = fixture.addInstance("Plain", makeSkeleton(1), group);
        const auto fox = fixture.addInstance("Fox", makeSkeleton(3, { assets::Socket{ .name = "Hat", .joint = "spine" } }), group);
        registry.get<Transform>(fox.holder).location = { -4.0f, 1.0f, 0.0f };
        const auto hat = registry.create("Hat");
        REQUIRE(registry.setParent(hat, group));
        registry.add<animation::JointAttachment>(hat, animation::JointAttachment{ .joint = "", .socket = "Hat" });
        fixture.world.begin();
        fixture.run(2, 0.25f);

        CHECK(animation::attachedPose(Entity{ registry, hat }) == fox.pose);
        CHECK(animation::attachedPose(Entity{ registry, hat }) != plain.pose);
        CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(fox.pose, 1)));

        // A socket no Pose below has yet is found once it is added to a loaded skeleton in place
        const auto cape = registry.create("Cape");
        REQUIRE(registry.setParent(cape, group));
        registry.add<animation::JointAttachment>(cape, animation::JointAttachment{ .joint = "", .socket = "Cape" });
        fixture.run(1, 0.25f);
        CHECK_FALSE(animation::attachedPose(Entity{ registry, cape }));
        registry.get<Pose>(plain.pose).skeleton.get()->sockets.push_back(assets::Socket{ .name = "Cape", .joint = "hip" });
        fixture.run(1, 0.25f);
        CHECK(animation::attachedPose(Entity{ registry, cape }) == plain.pose);
        CHECK(near(world::globalFromTransforms(registry, cape).matrix, fixture.jointInWorld(plain.pose, 0)));

        // Naming a joint instead finds the first Pose that has it
        registry.get<animation::JointAttachment>(hat).socket.clear();
        registry.get<animation::JointAttachment>(hat).joint = "spine";
        fixture.run(1, 0.25f);
        CHECK(animation::attachedPose(Entity{ registry, hat }) == plain.pose);
        CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(plain.pose, 1)));
    }

    TEST_CASE("JointAttachment below a holder whose instance is pending waits without warning and follows once it is placed")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto holder = registry.create("Fox");
        registry.add<PendingInstance>(holder);
        const auto hat = fixture.addAttachment(holder, "Hat", "spine");
        fixture.world.begin();
        fixture.run(2, 0.25f);
        CHECK(capture.warnings.empty());
        CHECK_FALSE(animation::attachedPose(Entity{ registry, hat }));

        // The instance is placed: the tag comes off and its entities arrive
        registry.remove<PendingInstance>(holder);
        const auto pose = registry.create("root");
        registry.get<Transform>(pose).location = { 0.0f, 0.0f, 2.0f };
        registry.add<Pose>(pose, Pose{ .skeleton = makeSkeleton() });
        REQUIRE(registry.setParent(pose, holder));
        fixture.run(1, 0.25f);
        CHECK(capture.warnings.empty());
        CHECK(animation::attachedPose(Entity{ registry, hat }) == pose);
        CHECK(near(registry.get<Transform>(hat).matrix(), registry.get<Transform>(pose).matrix() * registry.get<Pose>(pose).matrices.at(1)));
    }

    TEST_CASE("Animator and JointAttachment wait for a placed instance's skeleton without warning")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto fox = fixture.addInstance("Fox", pendingSkeleton(7));
        registry.add<Animator>(fox.holder, Animator{ .clip = makeClip({ translation("hip", { 0.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 1.0f }) }) });
        const auto hat = fixture.addAttachment(fox.holder, "Hat", "spine");
        fixture.world.begin();
        fixture.run(2, 0.25f);
        CHECK(capture.warnings.empty());

        loadSkeleton(registry.get<Pose>(fox.pose).skeleton);
        fixture.run(1, 0.25f);
        CHECK(capture.warnings.empty());
        CHECK(near(fixture.joint(fox.pose, 0).location, { 1.5f, 0.0f, 1.0f }));
        CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(fox.pose, 1)));
    }

    TEST_CASE("Animator, AnimationLayer and JointAttachment warn about a Pose whose skeleton has no slot")
    {
        LogCapture capture;
        Fixture fixture;
        auto& registry = fixture.registry();
        // Only an ID, which no load fills
        const auto fox = fixture.addInstance("Fox", assets::AssetRef<assets::Skeleton>{ assets::AssetId{ 7 } });
        registry.add<Animator>(fox.holder, Animator{ .clip = holdAt(1.0f, { "hip" }, 113) });
        registry.add<AnimationLayer>(fox.holder, AnimationLayer{ .clip = holdAt(4.0f, { "spine" }, 130), .joint = "spine", .loop = true, .playOnBegin = true, .fadeIn = 0.0f });
        const auto hat = fixture.addAttachment(fox.holder, "Hat", "spine");
        fixture.world.begin();
        fixture.run(2, 0.25f);
        const auto count = [&](std::string_view text) { return std::ranges::count_if(capture.warnings, [&](const std::string& warning) { return warning.contains(text); }); };
        CHECK(count("the channel of 'hip'") == 1);
        CHECK(count("the AnimationLayer of 'Fox'") == 1);
        CHECK(count("the JointAttachment of 'Hat'") == 1);

        // Code that gives the Pose a loaded skeleton later still gets all three bound
        registry.get<Pose>(fox.pose).skeleton = makeSkeleton(7);
        fixture.run(1, 0.25f);
        CHECK(fixture.hipX(fox.pose) == doctest::Approx(1.0f));
        CHECK(fixture.joint(fox.pose, 1).location.x == doctest::Approx(4.0f));
        CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(fox.pose, 1)));
        CHECK(capture.warnings.size() == 3);
    }

    TEST_CASE("JointAttachment reparented to another holder follows the new instance's Pose")
    {
        Fixture fixture;
        auto& registry = fixture.registry();
        const auto first = fixture.addInstance("FoxA");
        const auto second = fixture.addInstance("FoxB");
        registry.get<Transform>(second.holder).location = { -4.0f, 1.0f, 0.0f };
        const auto hat = fixture.addAttachment(first.holder, "Hat", "spine");
        fixture.world.begin();
        fixture.run(1, 0.25f);
        CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(first.pose, 1)));

        REQUIRE(registry.setParent(hat, second.holder));
        fixture.run(1, 0.25f);
        CHECK(animation::attachedPose(Entity{ registry, hat }) == second.pose);
        CHECK(near(world::globalFromTransforms(registry, hat).matrix, fixture.jointInWorld(second.pose, 1)));
    }

    TEST_CASE("Animation components register with their state fields")
    {
        reflect::TypeRegistry types;
        REQUIRE(animation::registerComponents(types));
        const auto* animator = types.find("Animator");
        REQUIRE(animator);
        const auto stateOf = [&](std::string_view name) {
            const auto* field = animator->findField(name);
            REQUIRE(field);
            return field->state;
        };
        CHECK_FALSE(stateOf("clip"));
        CHECK_FALSE(stateOf("blendClip"));
        CHECK_FALSE(stateOf("blend"));
        CHECK_FALSE(stateOf("speed"));
        CHECK(stateOf("time"));
        CHECK(stateOf("playing"));
        const auto* pose = types.find("Pose");
        REQUIRE(pose);
        REQUIRE(pose->fields.size() == 1);
        CHECK(pose->fields[0].name == "skeleton");
        const auto* attachment = types.find("JointAttachment");
        REQUIRE(attachment);
        for (const auto* name : { "joint", "location", "rotation", "scale" })
        {
            const auto* field = attachment->findField(name);
            REQUIRE(field);
            CHECK_FALSE(field->state);
        }
        const auto* renderer = types.find("SkinnedMeshRenderer");
        REQUIRE(renderer);
        const auto* poseField = renderer->findField("pose");
        REQUIRE(poseField);
        CHECK(poseField->kind == reflect::FieldKind::EntityRef);
        CHECK(renderer->findField("mesh"));
        CHECK(renderer->findField("material"));
    }
}
