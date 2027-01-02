#include "animated_gltf.h"

#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.assets.importers;
import aegis.math;
import test_support;

namespace
{
using namespace aegis;
using assets::AnimationInterpolation;
using assets::AnimationProperty;
using assets::ErrorCode;

using test_support::LogCapture;

// The animated document with 'from' replaced by 'to', which must be in it.
auto animated(std::string_view from = {}, std::string_view to = {}) -> std::string
{
    std::string text{ animatedGltf };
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
    return assets::importGltf(std::as_bytes(std::span{ text }), {}, "animated");
}

auto quat(float x, float y, float z, float w) -> math::Quat
{
    return math::Quat::fromXyzw(x, y, z, w);
}
}

TEST_SUITE("assets::importGltf animations")
{
    TEST_CASE("an animation becomes a clip whose channels keep their keys, one of each interpolation")
    {
        const auto model = import(animated());
        REQUIRE(model);
        REQUIRE(model->animations.size() == 2);
        const auto& walk = model->animations[0];
        CHECK(walk.name == "walk");
        CHECK(walk.duration == 2.0f);
        REQUIRE(walk.channels.size() == 3);

        const auto& tip = walk.channels[0];
        CHECK(tip.target == "tip");
        CHECK(tip.property == AnimationProperty::Rotation);
        CHECK(tip.interpolation == AnimationInterpolation::Step);
        CHECK(tip.times == std::vector{ 0.0f, 1.0f });
        CHECK(tip.rotations == std::vector{ quat(0.0f, 0.0f, 0.0f, 1.0f), quat(0.0f, 0.0f, 0.6f, 0.8f) });
        CHECK(tip.vectors.empty());

        const auto& upper = walk.channels[1];
        CHECK(upper.target == "upper");
        CHECK(upper.property == AnimationProperty::Translation);
        CHECK(upper.interpolation == AnimationInterpolation::Linear);
        CHECK(upper.times == std::vector{ 0.0f, 0.5f, 2.0f });
        CHECK(upper.vectors == std::vector{ math::Float3{ 0.0f, 1.0f, 0.0f }, math::Float3{ 0.0f, 1.5f, 0.0f }, math::Float3{ 0.0f, 1.0f, 0.0f } });
        CHECK(upper.rotations.empty());

        // A cubic spline keeps each key's in-tangent, value and out-tangent
        const auto& root = walk.channels[2];
        CHECK(root.target == "root");
        CHECK(root.property == AnimationProperty::Scale);
        CHECK(root.interpolation == AnimationInterpolation::CubicSpline);
        CHECK(root.times == std::vector{ 0.0f, 1.0f });
        CHECK(root.vectors == std::vector{ math::Float3{ 0.0f }, math::Float3{ 1.0f }, math::Float3{ 1.0f, 0.0f, 0.0f }, math::Float3{ 0.0f, 1.0f, 0.0f }, math::Float3{ 2.0f }, math::Float3{ 0.0f } });
    }

    TEST_CASE("an unnamed animation imports with an empty name")
    {
        const auto model = import(animated());
        REQUIRE(model);
        REQUIRE(model->animations.size() == 2);
        const auto& clip = model->animations[1];
        CHECK(clip.name.empty());
        CHECK(clip.duration == 2.0f);
        REQUIRE(clip.channels.size() == 1);
        CHECK(clip.channels[0].target == "upper");
        CHECK(clip.channels[0].property == AnimationProperty::Rotation);
        CHECK(clip.channels[0].interpolation == AnimationInterpolation::Linear);
        CHECK(clip.channels[0].rotations == std::vector{ quat(0.0f, 0.0f, 0.0f, 1.0f), quat(0.0f, 0.6f, 0.0f, 0.8f), quat(0.0f, 0.0f, 0.0f, 1.0f) });
    }

    TEST_CASE("an animation's keys stay node-local, with the model's root rotation kept apart")
    {
        const auto model = import(animated());
        REQUIRE(model);
        CHECK(model->rootRotation != math::Quat::identity());
        // The bind pose and the first key of upper's translation are the same node-local values
        const auto& upper = model->animations[0].channels[1];
        const auto node = std::ranges::find(model->nodes, std::string{ "upper" }, &assets::ModelNode::name);
        REQUIRE(node != model->nodes.end());
        CHECK(upper.vectors[0] == node->translation);
    }

    TEST_CASE("channels on a node outside the scene and morph-target weights are left out with warnings")
    {
        const LogCapture log;
        const auto model = import(animated());
        REQUIRE(model);
        CHECK(model->animations[0].channels.size() == 3);
        CHECK(std::ranges::none_of(model->animations[0].channels, [](const assets::AnimationChannel& c) { return c.target == "outside"; }));
        // Two weights channels, one warning for the clip
        CHECK(log.count("morph-target weights") == 1);
        CHECK(log.count("not in the imported scene") == 1);
    }

    TEST_CASE("a channel without a node is left out silently")
    {
        const LogCapture log;
        const auto model = import(animated(R"({"sampler": 1, "target": {"node": 5, "path": "translation"}})", R"({"sampler": 1, "target": {"path": "translation"}})"));
        REQUIRE(model);
        CHECK(model->animations[0].channels.size() == 3);
        CHECK(log.count("not in the imported scene") == 0);
    }

    TEST_CASE("a sampler whose values do not match its times is InvalidData")
    {
        // Six values for three linear keys
        const auto model = import(animated(R"({"input": 6, "output": 8, "interpolation": "LINEAR"})", R"({"input": 6, "output": 9, "interpolation": "LINEAR"})"));
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("glTF animation 'walk', channel 1"));
    }

    TEST_CASE("a rotation channel with Float3 values is InvalidData")
    {
        const auto model = import(animated(R"({"sampler": 0, "target": {"node": 3, "path": "rotation"}})", R"({"sampler": 1, "target": {"node": 3, "path": "rotation"}})"));
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("key times that are no floats are InvalidData")
    {
        // The VEC3 positions as the times of the second animation
        const auto model = import(animated(R"({"input": 6, "output": 11})", R"({"input": 0, "output": 11})"));
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("not float scalars"));
    }

    TEST_CASE("key times or values past their buffer view are InvalidData naming the channel")
    {
        std::string text;
        SUBCASE("times")
        {
            text = animated(R"json({"buffer": 1, "byteOffset": 0, "byteLength": 8})json", R"json({"buffer": 1, "byteOffset": 0, "byteLength": 4})json");
        }
        SUBCASE("rotations")
        {
            text = animated(R"json("byteOffset": 20, "byteLength": 32)json", R"json("byteOffset": 20, "byteLength": 28)json");
        }
        const auto model = import(text);
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("glTF animation 'walk', channel 0"));
    }

    TEST_CASE("translations past their buffer view are InvalidData naming the channel")
    {
        const auto model = import(animated(R"json("byteOffset": 52, "byteLength": 36)json", R"json("byteOffset": 52, "byteLength": 32)json"));
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("glTF animation 'walk', channel 1"));
    }

    TEST_CASE("a model without animations has no clips")
    {
        const auto model = import(animated(R"("animations": [)", R"("unused": [)"));
        REQUIRE(model);
        CHECK(model->animations.empty());
    }
}
