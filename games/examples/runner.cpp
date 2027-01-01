#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace animation = aegis::animation;
namespace math = aegis::math;

namespace examples
{
/// @brief Steers its entity over the ground by the axes MoveX (along the world's right axis) and MoveY (along its forward
///        axis), at a run while Sprint is down, and lets its Animator and AnimationLayer follow (docs/animation.md): it
///        stands, walks and runs by its speed, looks around on Look, and raises dust and sounds where its feet land
///
/// The entity has the Animator, the AnimationLayer and, below it, the model. A clip marker named as one of its children is
/// a footstep: that child, which a JointAttachment keeps at the foot, has the dust's ParticleEmitter.
/// @note It moves the Transform alone, through whatever is in the way. A character that collides needs a
///       CharacterController, as FirstPersonController drives one.
class Runner : public aegis::Script
{
public:
    AEGIS_FIELD(stand) aegis::AssetRef<aegis::AnimationClip> stand; // Also what the layer plays on Look
    AEGIS_FIELD(walk) aegis::AssetRef<aegis::AnimationClip> walk;
    AEGIS_FIELD(run) aegis::AssetRef<aegis::AnimationClip> run;
    AEGIS_FIELD(footstep) aegis::AssetRef<aegis::AudioClip> footstep;
    AEGIS_FIELD(camera) aegis::EntityRef camera; // Keeps its offset from the entity
    AEGIS_FIELD(walkSpeed, .min = 0.1, .step = 0.1, .unit = "m/s", .tooltip = "The speed the walk's feet hold still at") float walkSpeed{ 1.4f };
    // About the speed the run's feet hold still at: its front and rear ones differ
    AEGIS_FIELD(runSpeed, .min = 0.1, .step = 0.1, .unit = "m/s", .tooltip = "Above the walk's") float runSpeed{ 3.5f };
    AEGIS_FIELD(acceleration) float acceleration{ 6.0f };  // Meters per second squared
    AEGIS_FIELD(turnSpeed) float turnSpeed{ 6.0f };        // Radians per second
    AEGIS_FIELD(fadeSeconds) float fadeSeconds{ 0.25f };   // Between standing and moving
    AEGIS_FIELD(dust) std::uint32_t dust{ 8 };             // Particles per footstep
    AEGIS_FIELD(speed, .state = true) float speed{ 0.0f }; // Meters per second

    static void describe(auto& type)
    {
        type.template needs<aegis::Animator>();
        type.template needs<animation::AnimationLayer>();
    }

    void onCreate() override
    {
        if (const auto* view = find(camera).tryGet<aegis::Transform>())
            m_cameraOffset = view->location - entity().get<aegis::Transform>().location;
    }

    void onUpdate(float deltaSeconds) override
    {
        move(deltaSeconds);
        animate();
        // Once at a time: a second press would turn the head back to the clip's start in one frame
        if (input().action("Look").pressed() && !entity().get<animation::AnimationLayer>().playing)
            animation::playLayer(world(), entity(), stand);
        for (const auto& reached : events<animation::ClipMarkerReached>())
        {
            if (reached.entity == entity()) // Every script gets the markers of every entity
                land(reached.marker);
        }
    }

private:
    void move(float deltaSeconds)
    {
        const auto wish = math::worldRight * input().axis("MoveX") + math::worldForward * input().axis("MoveY");
        const float push = std::min(math::length(wish), 1.0f); // A diagonal is no faster
        const float target = push * (input().action("Sprint").down() ? runSpeed : walkSpeed);
        speed += math::clamp(target - speed, -acceleration * deltaSeconds, acceleration * deltaSeconds);

        // It goes where it faces, so a turn is an arc and its feet don't slide sideways
        auto& transform = entity().get<aegis::Transform>();
        if (push > 0.0f)
        {
            const auto forward = transform.forward();
            const float angle = std::atan2(math::dot(math::cross(forward, wish), math::worldUp), math::dot(forward, wish));
            const float turn = math::clamp(angle, -turnSpeed * deltaSeconds, turnSpeed * deltaSeconds);
            transform.rotation = math::normalize(math::Quat::fromAxisAngle(math::worldUp, turn) * transform.rotation);
        }
        transform.location += transform.forward() * (speed * deltaSeconds);
        if (auto* view = find(camera).tryGet<aegis::Transform>())
            view->location = transform.location + m_cameraOffset;
    }

    void animate() const
    {
        auto& animator = entity().get<aegis::Animator>();
        const bool standing = animator.clip == stand;
        // A cross-fade that starts during another drops the clip the first one came from, which shows as a jump, so each
        // one runs to its end
        const bool fading = animator.fadeFrom.id().valid();
        if (speed > 0.0f || (fading && !standing))
        {
            if (fading && standing)
                return;
            // Slower than its walk, it takes the same steps in more time
            animator.speed = std::min(speed / walkSpeed, 1.0f);
            const std::array points{ animation::ClipPoint{ walk, walkSpeed }, animation::ClipPoint{ run, runSpeed } };
            animation::blendClips(world(), entity(), points, speed, fadeSeconds);
        }
        else if (!standing)
        {
            // Held until the fade is over: the clip faded from shares the speed, and its feet would step on the spot
            animator.speed = 0.0f;
            animation::crossFade(entity(), stand, fadeSeconds);
        }
        else if (!fading)
        {
            animator.speed = 1.0f;
        }
    }

    // A foot has landed: the child named as the marker is at it
    void land(std::string_view marker) const
    {
        for (const auto foot : entity().children())
        {
            if (foot.name() != marker)
                continue;
            aegis::particles::burst(foot, dust);
            aegis::audio::playAt(world(), footstep, foot.worldLocation());
            return;
        }
    }

    math::Float3 m_cameraOffset{ 0.0f };
};

void registerRunner(aegis::GameTypes& types)
{
    types.script<Runner>("Runner");
}
}
