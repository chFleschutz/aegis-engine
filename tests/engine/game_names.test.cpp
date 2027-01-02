#include <doctest/doctest.h>

// Only these two, as in a game's source: every name below comes from aegis.game.
import std;
import aegis.game;

namespace
{
// A script that names what a game's scripts do, without the module a type comes from
class Names final : public aegis::Script
{
public:
    aegis::AssetRef<aegis::Scene> prefab;
    aegis::AssetRef<aegis::UiDocument> document;
    aegis::AssetRef<aegis::AudioClip> sound;
    aegis::AssetRef<aegis::AnimationClip> clip;
    aegis::AssetId level{ 7 };

    aegis::SoundId playing;
    aegis::InputSource jump{ aegis::Key::Space };
    aegis::CursorMode cursor{ aegis::CursorMode::Captured };
};
}

TEST_SUITE("aegis.game names")
{
    TEST_CASE("a source that imports only std and aegis.game names a script, its assets and its events")
    {
        const Names script;
        CHECK_FALSE(script.prefab.id().valid());
        CHECK_FALSE(script.document.id().valid());
        CHECK_FALSE(script.sound.id().valid());
        CHECK_FALSE(script.clip.id().valid());
        CHECK(script.level.value == 7);
        CHECK_FALSE(script.playing);
        CHECK(script.cursor == aegis::CursorMode::Captured);

        const aegis::SaveGameFinished saved{ .slot = "slot", .ok = true };
        const aegis::SceneChangeFinished changed{ .scene = script.level, .ok = true };
        const aegis::PlayerDataSaved written{ .type = "Records", .ok = true };
        CHECK((saved.ok && changed.ok && written.ok));
        CHECK(changed.scene == script.level);
    }

    TEST_CASE("it names the components of physics, audio, animation and particles")
    {
        const aegis::RigidBody body{ .motionType = aegis::MotionType::Kinematic };
        CHECK(body.motionType == aegis::MotionType::Kinematic);
        CHECK(aegis::CharacterController{}.height > 0.0f);
        aegis::Collider collider{ .shape = aegis::BoxShape{} };
        collider.shape = aegis::SphereShape{ .radius = 2.0f };
        CHECK(std::get<aegis::SphereShape>(collider.shape).radius == 2.0f);
        collider.shape = aegis::CapsuleShape{};
        collider.shape = aegis::MeshShape{};
        collider.shape = aegis::ConvexShape{};
        CHECK(std::holds_alternative<aegis::ConvexShape>(collider.shape));

        const aegis::SoundDesc sound{ .bus = aegis::AudioBus::Voice };
        CHECK(sound.bus == aegis::AudioBus::Voice);
        CHECK(aegis::MusicDesc{}.loop);
        CHECK_FALSE(aegis::AudioSource{}.clip.id().valid());

        CHECK(aegis::Animator{}.playOnBegin);
        CHECK_FALSE(aegis::AnimationLayer{}.playOnBegin);
        CHECK(aegis::ClipMarkerReached{ .entity = {}, .clip = {}, .marker = "Step" }.marker == "Step");
        CHECK_FALSE(aegis::ClipFinished{}.clip.id().valid());
        CHECK(aegis::JointAttachment{}.location == aegis::math::Float3{ 0.0f });
        CHECK(aegis::Pose{}.joints.empty());
        CHECK(aegis::ParticleEmitter{}.coneAngle > 0.0f);
        CHECK_FALSE(aegis::SceneInstance{}.scene.id().valid());
    }

    TEST_CASE("it names the inputs of an action and an axis")
    {
        const std::array<aegis::InputSource, 4> sources{ aegis::Key::Space, aegis::MouseButton::Left, aegis::GamepadButton::A, aegis::GamepadAxis::LeftX };
        CHECK(aegis::inputSourceName(sources[0]) == "Space");
        CHECK(aegis::inputSourceName(sources[1]) == "MouseLeft");
        CHECK(aegis::inputSourceName(sources[2]) == "GamepadA");
        CHECK(aegis::inputSourceName(sources[3]) == "GamepadLeftX");
        const aegis::AxisBinding walk{ .source = aegis::AxisPair{ .negative = aegis::Key::A, .positive = aegis::Key::D } };
        CHECK(walk.scale == 1.0f);
    }
}
