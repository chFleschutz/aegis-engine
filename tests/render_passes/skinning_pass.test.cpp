#include <doctest/doctest.h>

import std;
import aegis.assets;
import aegis.math;
import aegis.render_passes;

// GPU skinning's vertex blend (detail::skinVertex, the twin of skinning.slang) and which skinned instances the
// SkinningPass deforms in a frame (detail::viewFrusta, detail::insideAnyFrustum), without a device.

namespace
{
namespace math = aegis::math;
using aegis::assets::BoundingSphere;
using aegis::assets::SkinWeights;
using aegis::assets::Vertex;
using aegis::render_passes::FrameScene;
using aegis::render_passes::Instance;
using aegis::render_passes::detail::insideAnyFrustum;
using aegis::render_passes::detail::SkinOutputHistory;
using aegis::render_passes::detail::skinsOnGpu;
using aegis::render_passes::detail::skinVertex;
using aegis::render_passes::detail::toModelRows;
using aegis::render_passes::detail::viewFrusta;

constexpr float tolerance{ 1e-5f };

auto near(const math::Float3& a, const math::Float3& b) -> bool
{
    return math::length(a - b) < tolerance;
}

auto translation(float x, float y, float z) -> math::Float3x4
{
    return toModelRows(math::transformMatrix(math::Float3{ x, y, z }, math::Quat::identity(), math::Float3{ 1.0f }));
}

auto rotationZ(float degrees) -> math::Float3x4
{
    return toModelRows(math::transformMatrix(math::Float3{ 0.0f }, math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, math::radians(degrees)),
        math::Float3{ 1.0f }));
}

auto scale(float factor) -> math::Float3x4
{
    return toModelRows(math::transformMatrix(math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ factor }));
}

auto scale(float x, float y, float z) -> math::Float3x4
{
    return toModelRows(math::transformMatrix(math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ x, y, z }));
}

const Vertex vertex{
    .position = { 1.0f, 0.0f, 0.0f },
    .normal = { 1.0f, 0.0f, 0.0f },
    .uv = { 0.25f, 0.75f },
    .color = { 0.5f, 0.5f, 0.5f },
    .tangent = { 0.0f, 1.0f, 0.0f, -1.0f },
};

// All of the vertex's weight on 'joint'.
auto onJoint(std::uint16_t joint) -> SkinWeights
{
    return { .joints = { joint, 0, 0, 0 }, .weights = { 65535, 0, 0, 0 } };
}

auto cameraAt(const math::Float3& position) -> FrameScene::Camera
{
    // Looking down -z from 'position', 90 degrees wide, out to 100 m.
    return {
        .view = math::inverse(math::transformMatrix(position, math::Quat::identity(), math::Float3{ 1.0f })),
        .projection = math::perspective(math::radians(90.0f), 1.0f, 0.1f, 100.0f),
        .position = position,
    };
}
}

TEST_SUITE("render_passes::SkinningPass")
{
    TEST_CASE("the bind pose's identity palette leaves the vertex as it is")
    {
        const std::array palette{ toModelRows(math::Float4x4::identity()) };
        const auto skinned = skinVertex(vertex, onJoint(0), palette);
        CHECK(near(skinned.position, vertex.position));
        CHECK(near(skinned.normal, vertex.normal));
        CHECK(near(math::Float3{ skinned.tangent }, math::Float3{ vertex.tangent }));
        CHECK(skinned.tangent.w == vertex.tangent.w);
        CHECK(skinned.uv == vertex.uv);
        CHECK(skinned.color == vertex.color);
    }

    TEST_CASE("a vertex follows the joint its weights name")
    {
        const std::array palette{ translation(5.0f, 0.0f, 0.0f), translation(0.0f, 2.0f, 0.0f) };
        CHECK(near(skinVertex(vertex, onJoint(1), palette).position, { 1.0f, 2.0f, 0.0f }));
        CHECK(near(skinVertex(vertex, onJoint(0), palette).position, { 6.0f, 0.0f, 0.0f }));
        // A translation moves no direction.
        CHECK(near(skinVertex(vertex, onJoint(1), palette).normal, vertex.normal));
    }

    TEST_CASE("weights blend the joints' matrices")
    {
        const std::array palette{ translation(0.0f, 0.0f, 0.0f), translation(0.0f, 4.0f, 0.0f) };
        const SkinWeights quarter{ .joints = { 0, 1, 0, 0 }, .weights = { 49151, 16384, 0, 0 } };
        const auto skinned = skinVertex(vertex, quarter, palette);
        CHECK(skinned.position.x == doctest::Approx(1.0f));
        CHECK(skinned.position.y == doctest::Approx(4.0f * 16384.0f / 65535.0f));
    }

    TEST_CASE("a weight naming a joint past the palette moves nothing")
    {
        const std::array palette{ translation(0.0f, 2.0f, 0.0f) };
        const SkinWeights past{ .joints = { 0, 7, 0, 0 }, .weights = { 32768, 32767, 0, 0 } };
        const auto skinned = skinVertex(vertex, past, palette);
        CHECK(skinned.position.y == doctest::Approx(2.0f * 32768.0f / 65535.0f));
    }

    TEST_CASE("the normal and tangent turn with the joint and stay unit length under its scale")
    {
        const std::array palette{ rotationZ(90.0f) };
        const auto turned = skinVertex(vertex, onJoint(0), palette);
        CHECK(near(turned.position, { 0.0f, 1.0f, 0.0f }));
        CHECK(near(turned.normal, { 0.0f, 1.0f, 0.0f }));
        CHECK(near(math::Float3{ turned.tangent }, { -1.0f, 0.0f, 0.0f }));
        CHECK(turned.tangent.w == -1.0f);

        const std::array scaled{ scale(3.0f) };
        const auto grown = skinVertex(vertex, onJoint(0), scaled);
        CHECK(near(grown.position, { 3.0f, 0.0f, 0.0f }));
        CHECK(math::length(grown.normal) == doctest::Approx(1.0f));
        CHECK(math::length(math::Float3{ grown.tangent }) == doctest::Approx(1.0f));
    }

    TEST_CASE("a palette that mirrors on one axis negates the bitangent sign and one that mirrors on two keeps it")
    {
        // The vertex's tangent points along y with a sign of -1: a mirror of y turns the tangent over, a mirror of x
        // leaves it and turns the normal over. Either flips the bitangent cross(normal, tangent) the sign corrects.
        const std::array mirrorY{ scale(1.0f, -1.0f, 1.0f) };
        const auto mirroredY = skinVertex(vertex, onJoint(0), mirrorY);
        CHECK(near(math::Float3{ mirroredY.tangent }, { 0.0f, -1.0f, 0.0f }));
        CHECK(mirroredY.tangent.w == 1.0f);

        const std::array mirrorX{ scale(-2.0f, 2.0f, 2.0f) };
        const auto mirroredX = skinVertex(vertex, onJoint(0), mirrorX);
        CHECK(near(mirroredX.normal, { -1.0f, 0.0f, 0.0f }));
        CHECK(near(math::Float3{ mirroredX.tangent }, math::Float3{ vertex.tangent }));
        CHECK(mirroredX.tangent.w == 1.0f);

        // Two mirrors are a rotation by half a turn: the frame turns, its handedness stays.
        const std::array mirrorXY{ scale(-1.0f, -1.0f, 1.0f) };
        const auto turned = skinVertex(vertex, onJoint(0), mirrorXY);
        CHECK(near(math::Float3{ turned.tangent }, { 0.0f, -1.0f, 0.0f }));
        CHECK(turned.tangent.w == vertex.tangent.w);

        // The weighted sum mirrors, not each joint: a quarter of a mirror on x blended with the identity halves x and
        // mirrors nothing.
        const std::array blended{ scale(-1.0f, 1.0f, 1.0f), scale(1.0f) };
        const SkinWeights quarter{ .joints = { 0, 1, 0, 0 }, .weights = { 16384, 49151, 0, 0 } };
        CHECK(skinVertex(vertex, quarter, blended).tangent.w == vertex.tangent.w);
    }

    TEST_CASE("only the views with a camera have a frustum to skin for")
    {
        std::vector<FrameScene::View> views(3);
        views[0].camera = cameraAt({ 0.0f, 0.0f, 0.0f });
        views[2].camera = cameraAt({ 100.0f, 0.0f, 0.0f });
        CHECK(viewFrusta(views).size() == 2);
        CHECK(viewFrusta({}).empty());
    }

    TEST_CASE("an instance is skinned when its pose bounds are inside any view, a shadow view's too")
    {
        std::vector<FrameScene::View> views(2);
        views[0].camera = cameraAt({ 0.0f, 0.0f, 0.0f });
        views[1].kind = aegis::render_passes::ViewKind::Shadow;
        views[1].camera = cameraAt({ 100.0f, 0.0f, 0.0f });
        const auto frusta = viewFrusta(views);

        CHECK(insideAnyFrustum(BoundingSphere{ .center = { 0.0f, 0.0f, -10.0f }, .radius = 1.0f }, frusta));      // The main view's
        CHECK(insideAnyFrustum(BoundingSphere{ .center = { 100.0f, 0.0f, -10.0f }, .radius = 1.0f }, frusta));    // Only the shadow view's
        CHECK_FALSE(insideAnyFrustum(BoundingSphere{ .center = { 0.0f, 0.0f, 10.0f }, .radius = 1.0f }, frusta)); // Behind both
        CHECK_FALSE(insideAnyFrustum(BoundingSphere{ .center = { 0.0f, 0.0f, -10.0f }, .radius = 1.0f }, {}));    // No view
    }

    TEST_CASE("an output buffer holds last frame's pose only if the last execute wrote it")
    {
        SkinOutputHistory history;
        history.beginFrame();
        CHECK_FALSE(history.wroteLastFrame(0x1000)); // New buffers: nothing written yet
        history.record(0x1000);
        history.record(0x3000);

        history.beginFrame();
        CHECK(history.wroteLastFrame(0x1000));
        CHECK(history.wroteLastFrame(0x3000));
        CHECK_FALSE(history.wroteLastFrame(0x2000));
        history.record(0x2000); // 0x3000's instance is skipped this frame

        history.beginFrame();
        CHECK(history.wroteLastFrame(0x2000));
        CHECK_FALSE(history.wroteLastFrame(0x1000)); // Two executes ago
        CHECK_FALSE(history.wroteLastFrame(0x3000)); // Skipped: stale

        history.beginFrame();
        CHECK_FALSE(history.wroteLastFrame(0x2000)); // An execute that wrote nothing
    }

    TEST_CASE("an instance without a skinned mesh is not skinned on the GPU")
    {
        // A mesh with skin weights needs a device; the other conditions do not.
        Instance instance;
        instance.palette = { toModelRows(math::Float4x4::identity()) };
        CHECK_FALSE(skinsOnGpu(instance));
        CHECK_FALSE(skinsOnGpu(Instance{}));
    }
}
