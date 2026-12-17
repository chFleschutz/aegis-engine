#include <doctest/doctest.h>

import std;
import aegis.assets;
import aegis.math;
import aegis.render_passes.scene;

// A skinned instance's joint palette and its bounds, from the joint matrices of a pose. The skeleton is a chain of two
// joints along +y, its root one metre up and its tip one metre above: each joint's inverse bind matrix undoes its
// bind position.

namespace
{
namespace math = aegis::math;
using aegis::assets::BoundingSphere;
using aegis::assets::Joint;
using aegis::assets::MaterialTemplate;
using aegis::assets::MaterialVariant;
using aegis::assets::Skeleton;
using aegis::render_passes::Instance;
using aegis::render_passes::InstanceId;
using aegis::render_passes::InstanceStore;
using aegis::render_passes::detail::jointPalette;
using aegis::render_passes::detail::skinnedBoundingSphere;
using aegis::render_passes::detail::toModelRows;

auto translation(float x, float y, float z) -> math::Float4x4
{
    return math::transformMatrix(math::Float3{ x, y, z }, math::Quat::identity(), math::Float3{ 1.0f });
}

auto makeSkeleton(float rootRadius = 0.5f, float tipRadius = 0.25f) -> std::shared_ptr<const Skeleton>
{
    auto skeleton = std::make_shared<Skeleton>();
    skeleton->joints.push_back(Joint{
        .name = "Root",
        .translation = { 0.0f, 1.0f, 0.0f },
        .inverseBind = translation(0.0f, -1.0f, 0.0f),
        .radius = rootRadius,
    });
    skeleton->joints.push_back(Joint{
        .name = "Tip",
        .parent = 0u,
        .translation = { 0.0f, 1.0f, 0.0f },
        .inverseBind = translation(0.0f, -2.0f, 0.0f),
        .radius = tipRadius,
    });
    return skeleton;
}

// The joint matrices of the bind pose: each joint at its bind position.
auto bindPose() -> std::vector<math::Float4x4>
{
    return { translation(0.0f, 1.0f, 0.0f), translation(0.0f, 2.0f, 0.0f) };
}

auto transformPoint(const math::Float3x4& rows, const math::Float3& point) -> math::Float3
{
    const math::Float4 homogeneous{ point, 1.0f };
    return { math::dot(rows.row(0), homogeneous), math::dot(rows.row(1), homogeneous), math::dot(rows.row(2), homogeneous) };
}

// Whether 'outer' contains the sphere at 'center' with 'radius', within float error.
auto contains(const BoundingSphere& outer, const math::Float3& center, float radius) -> bool
{
    return math::length(center - outer.center) + radius <= outer.radius + 1e-4f;
}

auto makeVariant() -> MaterialVariant
{
    return MaterialVariant{ .materialTemplate = std::make_shared<const MaterialTemplate>() };
}

auto skinned(const std::shared_ptr<const Skeleton>& skeleton, std::span<const math::Float4x4> joints,
    const math::Float4x4& model = math::Float4x4::identity()) -> Instance
{
    Instance instance;
    instance.model = toModelRows(model);
    instance.skeleton = skeleton;
    instance.palette = jointPalette(joints, *skeleton);
    return instance;
}
}

TEST_SUITE("render_passes::detail::jointPalette")
{
    TEST_CASE("the bind pose's palette is the identity")
    {
        const auto skeleton = makeSkeleton();
        const auto palette = jointPalette(bindPose(), *skeleton);
        REQUIRE(palette.size() == 2);
        for (const auto& matrix : palette)
            CHECK(math::nearlyEqual(matrix, toModelRows(math::Float4x4::identity())));
    }

    TEST_CASE("a joint turned a quarter about +z turns the vertices it skins about its bind position")
    {
        const auto skeleton = makeSkeleton();
        auto pose = bindPose();
        pose[1] = math::transformMatrix(math::Float3{ 0.0f, 2.0f, 0.0f },
            math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, math::pi<float> / 2.0f), math::Float3{ 1.0f });
        const auto palette = jointPalette(pose, *skeleton);

        // A vertex one metre in +x of the tip's bind position turns to one metre in +y of it; the root's stay put.
        CHECK(math::nearlyEqual(transformPoint(palette[1], { 1.0f, 2.0f, 0.0f }), math::Float3{ 0.0f, 3.0f, 0.0f }, 1e-5f));
        CHECK(math::nearlyEqual(transformPoint(palette[0], { 1.0f, 1.0f, 0.0f }), math::Float3{ 1.0f, 1.0f, 0.0f }, 1e-5f));
    }
}

TEST_SUITE("render_passes::detail::skinnedBoundingSphere")
{
    TEST_CASE("the bind pose's sphere holds each joint's sphere at its bind position")
    {
        const auto skeleton = makeSkeleton();
        const auto bounds = skinnedBoundingSphere(jointPalette(bindPose(), *skeleton), *skeleton);
        REQUIRE(bounds);
        CHECK(contains(*bounds, { 0.0f, 1.0f, 0.0f }, 0.5f));
        CHECK(contains(*bounds, { 0.0f, 2.0f, 0.0f }, 0.25f));
        // Centred in the joints' box, y in [0.5, 2.25]
        CHECK(bounds->center.y == doctest::Approx(1.375f));
        CHECK(bounds->radius == doctest::Approx(0.875f));
    }

    TEST_CASE("the sphere follows a moved joint")
    {
        const auto skeleton = makeSkeleton();
        auto pose = bindPose();
        pose[1] = translation(5.0f, 2.0f, 0.0f);
        const auto bounds = skinnedBoundingSphere(jointPalette(pose, *skeleton), *skeleton);
        REQUIRE(bounds);
        CHECK(contains(*bounds, { 5.0f, 2.0f, 0.0f }, 0.25f));
        CHECK(contains(*bounds, { 0.0f, 1.0f, 0.0f }, 0.5f));
        CHECK(bounds->center.x > 2.0f);
    }

    TEST_CASE("a scaled joint grows its sphere by its largest axis")
    {
        const auto skeleton = makeSkeleton();
        auto pose = bindPose();
        pose[1] = math::transformMatrix(math::Float3{ 0.0f, 2.0f, 0.0f }, math::Quat::identity(), math::Float3{ 1.0f, 3.0f, 1.0f });
        const auto bounds = skinnedBoundingSphere(jointPalette(pose, *skeleton), *skeleton);
        REQUIRE(bounds);
        CHECK(contains(*bounds, { 0.0f, 2.0f, 0.0f }, 0.75f));
    }

    TEST_CASE("joints that weight no vertex give no sphere, and add nothing to one")
    {
        const auto none = makeSkeleton(0.0f, 0.0f);
        CHECK_FALSE(skinnedBoundingSphere(jointPalette(bindPose(), *none), *none));

        const auto tipOnly = makeSkeleton(0.0f, 0.25f);
        const auto bounds = skinnedBoundingSphere(jointPalette(bindPose(), *tipOnly), *tipOnly);
        REQUIRE(bounds);
        CHECK(math::nearlyEqual(bounds->center, math::Float3{ 0.0f, 2.0f, 0.0f }));
        CHECK(bounds->radius == doctest::Approx(0.25f));
    }
}

TEST_SUITE("render_passes::InstanceStore skinned instances")
{
    TEST_CASE("a skinned instance's bounds are its joints' sphere, placed by its model matrix")
    {
        InstanceStore store;
        const auto skeleton = makeSkeleton();
        const auto pose = bindPose();
        REQUIRE(store.add(skinned(skeleton, pose, translation(10.0f, 0.0f, 0.0f)), makeVariant(), true));

        const auto local = skinnedBoundingSphere(jointPalette(pose, *skeleton), *skeleton);
        REQUIRE(local);
        const auto& bounds = store.dynamicBounds()[0];
        CHECK(math::nearlyEqual(bounds.center, local->center + math::Float3{ 10.0f, 0.0f, 0.0f }));
        CHECK(bounds.radius == doctest::Approx(local->radius));
    }

    TEST_CASE("the bounds follow a moved joint")
    {
        InstanceStore store;
        const auto variant = makeVariant();
        const auto skeleton = makeSkeleton();
        const auto id = store.add(skinned(skeleton, bindPose()), variant, true);
        REQUIRE(id);

        auto pose = bindPose();
        pose[1] = translation(5.0f, 2.0f, 0.0f);
        REQUIRE(store.update(*id, skinned(skeleton, pose), variant));
        CHECK(contains(store.dynamicBounds()[0], { 5.0f, 2.0f, 0.0f }, 0.25f));
        CHECK(contains(store.dynamicBounds()[0], { 0.0f, 1.0f, 0.0f }, 0.5f));
    }

    TEST_CASE("without a joint that weights a vertex, the bounds are the mesh's")
    {
        InstanceStore store;
        const auto skeleton = makeSkeleton(0.0f, 0.0f);
        REQUIRE(store.add(skinned(skeleton, bindPose(), translation(3.0f, 0.0f, 0.0f)), makeVariant(), true));
        // No mesh either: a radius of 0 at the model's origin.
        CHECK(math::nearlyEqual(store.dynamicBounds()[0].center, math::Float3{ 3.0f, 0.0f, 0.0f }));
        CHECK(store.dynamicBounds()[0].radius == 0.0f);
    }

    TEST_CASE("a new skinned instance has no motion: its previous palette is its palette")
    {
        InstanceStore store;
        const auto skeleton = makeSkeleton();
        const auto id = store.add(skinned(skeleton, bindPose()), makeVariant(), true);
        REQUIRE(id);
        CHECK(store.get(*id).previousPalette == store.get(*id).palette);
    }

    TEST_CASE("an update keeps the previous palette until the end of the frame, which marks the instance dirty again")
    {
        InstanceStore store;
        const auto variant = makeVariant();
        const auto skeleton = makeSkeleton();
        const auto id = store.add(skinned(skeleton, bindPose()), variant, true);
        REQUIRE(id);
        store.endFrame();
        const auto bind = store.get(*id).palette;

        auto pose = bindPose();
        pose[1] = translation(5.0f, 2.0f, 0.0f);
        REQUIRE(store.update(*id, skinned(skeleton, pose), variant));
        CHECK(store.get(*id).previousPalette == bind);
        CHECK_FALSE(store.dynamicDirty().empty());

        store.endFrame();
        CHECK(store.get(*id).previousPalette == store.get(*id).palette);
        CHECK_FALSE(store.dynamicDirty().empty()); // The GPU copy of the previous palette catches up

        store.endFrame();
        CHECK(store.dynamicDirty().empty());
    }

    TEST_CASE("an update with the same palette leaves the instance clean")
    {
        InstanceStore store;
        const auto variant = makeVariant();
        const auto skeleton = makeSkeleton();
        const auto id = store.add(skinned(skeleton, bindPose()), variant, true);
        REQUIRE(id);
        store.endFrame();

        REQUIRE(store.update(*id, skinned(skeleton, bindPose()), variant));
        CHECK(store.dynamicDirty().empty());
    }

    TEST_CASE("markAllDirty forgets the palette's motion")
    {
        InstanceStore store;
        const auto variant = makeVariant();
        const auto skeleton = makeSkeleton();
        const auto id = store.add(skinned(skeleton, bindPose()), variant, true);
        REQUIRE(id);
        store.endFrame();

        auto pose = bindPose();
        pose[1] = translation(5.0f, 2.0f, 0.0f);
        REQUIRE(store.update(*id, skinned(skeleton, pose), variant));
        store.markAllDirty();
        CHECK(store.get(*id).previousPalette == store.get(*id).palette);
    }
}
