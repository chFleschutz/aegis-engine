#include "skinned_gltf.h"

#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.assets.importers;
import aegis.core;
import aegis.math;

namespace
{
using namespace aegis;
using assets::ErrorCode;
using assets::SkinWeights;

// Collects log warnings while alive.
class LogCapture
{
public:
    LogCapture()
    {
        log::setSink([this](const log::Message& message) {
            if (message.level == log::Level::Warn)
                warnings.emplace_back(message.text);
        });
    }
    ~LogCapture() { log::setSink({}); }
    LogCapture(const LogCapture&) = delete;
    auto operator=(const LogCapture&) -> LogCapture& = delete;

    [[nodiscard]] auto mentions(std::string_view text) const -> bool
    {
        return std::ranges::any_of(warnings, [&](const std::string& w) { return w.contains(text); });
    }

    std::vector<std::string> warnings;
};

// The skinned document with 'from' replaced by 'to', which must be in it.
auto skinned(std::string_view from = {}, std::string_view to = {}) -> std::string
{
    std::string text{ skinnedGltf };
    if (!from.empty())
    {
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
    }
    return text;
}

auto import(std::string_view text) -> std::expected<assets::ModelData, assets::Error>
{
    return assets::importGltf(std::as_bytes(std::span{ text }), {}, "skinned");
}

// The skin weights of the vertex at 'position' of the model's one primitive.
auto weightsAt(const assets::ModelData& model, math::Float3 position) -> SkinWeights
{
    const auto& mesh = model.meshes.at(0).primitives.at(0).mesh;
    REQUIRE(mesh.skinWeights.size() == mesh.vertices.size());
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i)
    {
        if (mesh.vertices[i].position == position)
            return mesh.skinWeights[i];
    }
    FAIL("no vertex at the position");
    return {};
}

using Slots = std::array<std::uint16_t, 4>;

// The skinned document with a second copy of the rig, root2 -> upper2 -> helper2 -> tip2 (nodes 6, 7, 9, 8), and a
// node 'copy' that skins the mesh with the skin 'copyRig' of those joints, listed as 'joints' and without inverse bind
// matrices. "[8, 6, 7]" lists them as the first skin does (tip, root, upper).
auto twoCopies(std::string_view joints) -> std::string
{
    auto text = skinned(R"("joints": [3, 1, 2] } ])", std::format(R"("joints": [3, 1, 2] }}, {{ "name": "copyRig", "joints": {} }} ])", joints));
    const auto replace = [&text](std::string_view from, std::string_view to) {
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
    };
    replace(R"({ "name": "helper", "children": [3] })", R"({ "name": "helper", "children": [3] },
    { "name": "copy", "mesh": 0, "skin": 1 },
    { "name": "root2", "children": [7] },
    { "name": "upper2", "translation": [0, 1, 0], "children": [9] },
    { "name": "tip2", "translation": [0, 1, 0], "rotation": [0, 0, 0.6, 0.8] },
    { "name": "helper2", "children": [8] })");
    replace(R"("nodes": [0, 1] })", R"("nodes": [0, 1, 5, 6] })");
    return text;
}

auto node(const assets::ModelData& model, std::string_view name) -> const assets::ModelNode&
{
    const auto found = std::ranges::find(model.nodes, name, &assets::ModelNode::name);
    REQUIRE(found != model.nodes.end());
    return *found;
}
}

TEST_SUITE("assets::importGltf skins")
{
    TEST_CASE("a skin becomes a skeleton whose joints follow the hierarchy")
    {
        const auto model = import(skinned());
        REQUIRE(model);
        REQUIRE(model->skeletons.size() == 1);
        const auto& skeleton = model->skeletons[0];
        CHECK(skeleton.name == "rig");
        REQUIRE(skeleton.joints.size() == 3);

        // The file lists tip, root, upper; a parent comes first, and tip's parent is upper past the helper node
        const auto& root = skeleton.joints[0];
        const auto& upper = skeleton.joints[1];
        const auto& tip = skeleton.joints[2];
        CHECK(root.name == "root");
        CHECK(upper.name == "upper");
        CHECK(tip.name == "tip");
        CHECK_FALSE(root.parent);
        CHECK(upper.parent == 0u);
        CHECK(tip.parent == 1u);
        // Walk order: mesh, root, upper, helper, tip
        CHECK(model->skeletonJointNodes == std::vector<std::vector<std::uint32_t>>{ { 1, 2, 4 } });
    }

    TEST_CASE("joints keep their bind pose and inverse bind matrices")
    {
        const auto model = import(skinned());
        REQUIRE(model);
        const auto& joints = model->skeletons.at(0).joints;
        CHECK(joints[1].translation == math::Float3{ 0, 1, 0 });
        CHECK(joints[2].translation == math::Float3{ 0, 1, 0 });
        CHECK(joints[2].rotation == math::Quat::fromXyzw(0.0f, 0.0f, 0.6f, 0.8f));
        CHECK(joints[2].scale == math::Float3{ 1, 1, 1 });

        // Translations by minus each joint's bind position, in the last column
        auto expected = math::Float4x4::identity();
        CHECK(joints[0].inverseBind == expected);
        expected[1, 3] = -1.0f;
        CHECK(joints[1].inverseBind == expected);
        expected[1, 3] = -2.0f;
        CHECK(joints[2].inverseBind == expected);
    }

    TEST_CASE("a joint below a non-joint node keeps that node's transform as its parent offset")
    {
        // helper, between upper and tip, moves by 1 along x and turns by 90 degrees about z
        const auto model = import(skinned(R"({ "name": "helper", "children": [3] })",
            R"({ "name": "helper", "translation": [1, 0, 0], "rotation": [0, 0, 0.7071068, 0.7071068], "children": [3] })"));
        REQUIRE(model);
        const auto& joints = model->skeletons.at(0).joints;
        REQUIRE(joints.size() == 3);
        CHECK(joints[0].parentOffset == math::Float4x4::identity());
        CHECK(joints[1].parentOffset == math::Float4x4::identity());

        // Rows: x goes to y, y to minus x, then the move along x
        const auto& offset = joints[2].parentOffset;
        const std::array<std::array<float, 4>, 4> expected{ { { 0, -1, 0, 1 }, { 1, 0, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } };
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t column = 0; column < 4; ++column)
            {
                CAPTURE(row);
                CAPTURE(column);
                CHECK(offset[row, column] == doctest::Approx(expected[row][column]).epsilon(1e-5));
            }
        }
        // tip keeps its own node's transform, the values a clip's keys replace
        CHECK(joints[2].parent == 1u);
        CHECK(joints[2].translation == math::Float3{ 0, 1, 0 });
        CHECK(joints[2].rotation == math::Quat::fromXyzw(0.0f, 0.0f, 0.6f, 0.8f));
        CHECK(joints[2].scale == math::Float3{ 1, 1, 1 });
    }

    TEST_CASE("a root joint's non-joint ancestors are no parent offset")
    {
        // A transformed node above root: the model scene's entities above the Pose place it
        auto text = skinned(R"({ "name": "helper", "children": [3] })", R"({ "name": "helper", "children": [3] }, { "name": "base", "translation": [0, 0, 3], "children": [1] })");
        const auto at = text.find(R"("nodes": [0, 1] })");
        REQUIRE(at != std::string::npos);
        text.replace(at, std::string_view{ R"("nodes": [0, 1] })" }.size(), R"("nodes": [0, 5] })");
        const auto model = import(text);
        REQUIRE(model);
        const auto& joints = model->skeletons.at(0).joints;
        REQUIRE(joints.size() == 3);
        CHECK(joints[0].name == "root");
        CHECK(joints[0].parentOffset == math::Float4x4::identity());
    }

    TEST_CASE("the weights index the skeleton's joints, normalized and quantized")
    {
        const auto model = import(skinned());
        REQUIRE(model);
        // Joints 0 root, 1 upper, 2 tip
        CHECK(weightsAt(*model, { 0, 0, 0 }) == SkinWeights{ .joints = Slots{ 0, 0, 0, 0 }, .weights = Slots{ 65535, 0, 0, 0 } });
        CHECK(weightsAt(*model, { 1, 0, 0 }) == SkinWeights{ .joints = Slots{ 0, 1, 0, 0 }, .weights = Slots{ 32767, 32768, 0, 0 } });
        CHECK(weightsAt(*model, { 0, 2, 0 }) == SkinWeights{ .joints = Slots{ 2, 0, 0, 0 }, .weights = Slots{ 65535, 0, 0, 0 } });
        CHECK(weightsAt(*model, { 1, 2, 0 }) == SkinWeights{ .joints = Slots{ 2, 1, 0, 0 }, .weights = Slots{ 49151, 16384, 0, 0 } });
    }

    TEST_CASE("a joint's radius reaches the vertices it weights")
    {
        const auto model = import(skinned());
        REQUIRE(model);
        const auto& joints = model->skeletons.at(0).joints;
        CHECK(joints[0].radius == doctest::Approx(1.0f));            // Root at the origin: vertex (1, 0, 0)
        CHECK(joints[1].radius == doctest::Approx(std::sqrt(2.0f))); // Upper at (0, 1, 0): (1, 0, 0) and (1, 2, 0)
        CHECK(joints[2].radius == doctest::Approx(1.0f));            // Tip at (0, 2, 0): vertex (1, 2, 0)
    }

    TEST_CASE("nodes name their skeleton and the skeleton they are a joint of")
    {
        const auto model = import(skinned());
        REQUIRE(model);
        // Walk order: mesh, root, upper, helper, tip
        REQUIRE(model->nodes.size() == 5);
        CHECK(model->nodes[0].name == "mesh");
        CHECK(model->nodes[0].skeleton == 0u);
        CHECK_FALSE(model->nodes[0].joint);
        const std::array<std::optional<std::uint32_t>, 5> joints{ std::nullopt, 0u, 0u, std::nullopt, 0u };
        for (std::size_t i = 0; i < joints.size(); ++i)
        {
            CAPTURE(model->nodes[i].name);
            CHECK(model->nodes[i].joint == joints[i]);
            if (i > 0)
                CHECK_FALSE(model->nodes[i].skeleton);
        }
        CHECK(model->nodes[4].name == "tip");
    }

    TEST_CASE("without inverse bind matrices every joint's is the identity")
    {
        const auto model = import(skinned(R"("inverseBindMatrices": 2, )", ""));
        REQUIRE(model);
        const auto& joints = model->skeletons.at(0).joints;
        for (const auto& joint : joints)
            CHECK(joint.inverseBind == math::Float4x4::identity());
        // Every joint's bind position is then the origin
        CHECK(joints[1].radius == doctest::Approx(std::sqrt(5.0f)));
    }

    TEST_CASE("a mesh no node skins imports static")
    {
        const auto model = import(skinned(R"("mesh": 0, "skin": 0)", R"("mesh": 0)"));
        REQUIRE(model);
        CHECK(model->skeletons.empty());
        CHECK(model->meshes.at(0).primitives.at(0).mesh.skinWeights.empty());
        CHECK(std::ranges::none_of(model->nodes, [](const assets::ModelNode& node) { return node.joint || node.skeleton; }));
    }

    TEST_CASE("more than one set of joints keeps the four largest weights and warns")
    {
        LogCapture log;
        const auto model = import(skinned(R"("WEIGHTS_0": 1 })", R"("WEIGHTS_0": 1, "JOINTS_1": 3, "WEIGHTS_1": 1 })"));
        REQUIRE(model);
        CHECK(log.mentions("2 sets of joints"));
        // Each influence twice: root and upper share vertex 1 four ways
        CHECK(weightsAt(*model, { 1, 0, 0 }).weights == Slots{ 16383, 16384, 16384, 16384 });
        CHECK(weightsAt(*model, { 0, 2, 0 }).joints == Slots{ 2, 2, 0, 0 });
    }

    TEST_CASE("a node that skins a shared mesh with a skin that orders its joints alike names its own skeleton")
    {
        LogCapture log;
        const auto model = import(twoCopies("[8, 6, 7]"));
        REQUIRE(model);
        CHECK(log.warnings.empty());
        REQUIRE(model->skeletons.size() == 2);
        CHECK(model->skeletons[1].name == "copyRig");
        CHECK(node(*model, "mesh").skeleton == 0u);
        CHECK(node(*model, "copy").skeleton == 1u);
        CHECK(node(*model, "root2").joint == 1u);
        CHECK(node(*model, "tip2").joint == 1u);
        // Each skeleton's radii against its own joints: the copy's bind at the origin (see the case without inverse binds)
        const auto& joints = model->skeletons[0].joints;
        CHECK(joints[0].radius == doctest::Approx(1.0f));
        CHECK(joints[1].radius == doctest::Approx(std::sqrt(2.0f)));
        CHECK(joints[2].radius == doctest::Approx(1.0f));
        const auto& copyJoints = model->skeletons[1].joints;
        REQUIRE(copyJoints.size() == 3);
        CHECK(copyJoints[0].name == "root2");
        CHECK(copyJoints[0].radius == doctest::Approx(1.0f));
        CHECK(copyJoints[1].radius == doctest::Approx(std::sqrt(5.0f)));
        CHECK(copyJoints[2].radius == doctest::Approx(std::sqrt(5.0f)));
    }

    TEST_CASE("a node that skins a shared mesh with a skin that orders its joints differently names the first skeleton and warns")
    {
        LogCapture log;
        // The copy's joints in walk order: JOINTS_0's 0 is root2 for the copy, but tip for the mesh's weights
        const auto model = import(twoCopies("[6, 7, 8]"));
        REQUIRE(model);
        CHECK(log.mentions("skinned with skins 0 and 1, which order their joints differently"));
        REQUIRE(model->skeletons.size() == 2);
        CHECK(node(*model, "copy").skeleton == 0u);
        CHECK(node(*model, "root2").joint == 1u);
        // The weights are measured against the first skin's joints only
        CHECK(std::ranges::all_of(model->skeletons[1].joints, [](const assets::Joint& joint) { return joint.radius == 0.0f; }));
    }

    TEST_CASE("a node that skins a shared mesh with a skin of other joints names the first skeleton and warns")
    {
        LogCapture log;
        // Node 5, "copy", skins the mesh with a skin of root alone
        auto text = skinned(R"("joints": [3, 1, 2] } ])", R"("joints": [3, 1, 2] }, { "name": "other", "joints": [1] } ])");
        const auto replace = [&text](std::string_view from, std::string_view to) {
            const auto at = text.find(from);
            REQUIRE(at != std::string::npos);
            text.replace(at, from.size(), to);
        };
        replace(R"({ "name": "helper", "children": [3] })", R"({ "name": "helper", "children": [3] }, { "name": "copy", "mesh": 0, "skin": 1 })");
        replace(R"("nodes": [0, 1] })", R"("nodes": [0, 1, 5] })");
        const auto model = import(text);
        REQUIRE(model);
        CHECK(log.mentions("skinned with skins 0 and 1"));
        REQUIRE(model->skeletons.size() == 2);
        const auto copy = std::ranges::find(model->nodes, std::string{ "copy" }, &assets::ModelNode::name);
        REQUIRE(copy != model->nodes.end());
        CHECK(copy->skeleton == 0u);
        // root is a joint of both skins and names the first
        const auto root = std::ranges::find(model->nodes, std::string{ "root" }, &assets::ModelNode::name);
        REQUIRE(root != model->nodes.end());
        CHECK(root->joint == 0u);
        REQUIRE(model->skeletonJointNodes.size() == 2);
        CHECK(model->skeletonJointNodes[1] == std::vector<std::uint32_t>{ 1 });
        // The weights are measured against the first skin's joints only
        CHECK(model->skeletons[1].joints.at(0).radius == 0.0f);
        CHECK(model->skeletons[0].joints[1].radius == doctest::Approx(std::sqrt(2.0f)));
    }

    TEST_CASE("a joint outside the imported scene is an error")
    {
        const auto model = import(skinned(R"("scenes": [ { "nodes": [0, 1] } ])", R"("scenes": [ { "nodes": [0] } ])"));
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("not in the imported scene"));
    }

    TEST_CASE("a weighted joint past the skin's joints is an error")
    {
        // Without upper, JOINTS_0's index 2 names no joint
        const auto model = import(skinned(R"("joints": [3, 1, 2])", R"("joints": [3, 1])"));
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("names joint 2"));
    }

    TEST_CASE("a joint listed twice is an error")
    {
        const auto model = import(skinned(R"("joints": [3, 1, 2])", R"("joints": [3, 1, 3])"));
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("twice"));
    }

    TEST_CASE("JOINTS without WEIGHTS is an error")
    {
        const auto model = import(skinned(R"(, "WEIGHTS_0": 1 })", " }"));
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("WEIGHTS_0"));
    }
}
