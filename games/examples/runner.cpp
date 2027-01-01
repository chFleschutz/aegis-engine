import std;
import aegis.game;

namespace animation = aegis::animation;
namespace math = aegis::math;

namespace
{
/// @brief Steers its entity over the ground by the axes MoveX (along the world's right axis) and MoveY (along its forward
///        axis), at a run while Sprint is down, and lets its Animator and AnimationLayer follow (docs/animation.md): it
///        stands, walks and runs by its speed, looks around on Look, and raises dust and sounds where its feet land
///
/// The entity has the Animator, the AnimationLayer and, below it, the model. A clip marker named as one of its children is
/// a footstep: that child, which a JointAttachment keeps at the foot, has the dust's ParticleEmitter.
/// @note It moves the Transform alone, through whatever is in the way. A character that collides needs a
///       physics::CharacterController, as FirstPersonController drives one.
class Runner : public aegis::scripting::Script
{
public:
    // Registered fields: speeds in meters per second
    aegis::assets::AssetRef<aegis::assets::AnimationClip> stand; // Also what the layer plays on Look
    aegis::assets::AssetRef<aegis::assets::AnimationClip> walk;
    aegis::assets::AssetRef<aegis::assets::AnimationClip> run;
    aegis::assets::AssetRef<aegis::assets::AudioClip> footstep;
    aegis::EntityRef camera;    // Keeps its offset from the entity
    float walkSpeed{ 1.4f };    // The speed at which the feet of 'walk' stay where they land
    float runSpeed{ 3.5f };     // ... and about those of 'run', whose front and rear feet differ
    float acceleration{ 6.0f }; // Meters per second squared
    float turnSpeed{ 6.0f };    // Radians per second
    float fadeSeconds{ 0.25f }; // Between standing and moving
    std::uint32_t dust{ 8 };    // Particles per footstep

    float speed{ 0.0f }; // A state field

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!context.has<animation::Animator, animation::AnimationLayer>())
            aegis::log::warn("Runner on '{}' needs an Animator and an AnimationLayer", context.get<aegis::Name>().name);
        if (const auto* view = cameraTransform(context))
            m_cameraOffset = view->location - context.get<aegis::Transform>().location;
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float deltaSeconds) override
    {
        move(context, deltaSeconds);
        if (context.has<animation::Animator>())
            animate(context);
        // Once at a time: a second press would turn the head back to the clip's start in one frame
        if (context.input().action("Look").pressed() && context.has<animation::AnimationLayer>() && !context.get<animation::AnimationLayer>().playing)
            animation::playLayer(context.registry(), context.entity(), stand);
        for (const auto& reached : context.events<animation::ClipMarkerReached>())
        {
            if (reached.entity == context.entity()) // Every script gets the markers of every entity
                land(context, reached.marker);
        }
    }

private:
    void move(aegis::scripting::ScriptContext& context, float deltaSeconds)
    {
        const auto& input = context.input();
        const auto wish = math::world::right<float> * input.axis("MoveX") + math::world::forward<float> * input.axis("MoveY");
        const float push = std::min(math::length(wish), 1.0f); // A diagonal is no faster
        const float target = push * (input.action("Sprint").down() ? runSpeed : walkSpeed);
        speed += math::clamp(target - speed, -acceleration * deltaSeconds, acceleration * deltaSeconds);

        // It goes where it faces, so a turn is an arc and its feet don't slide sideways
        auto& transform = context.get<aegis::Transform>();
        if (push > 0.0f)
        {
            const auto forward = transform.forward();
            const float angle = std::atan2(math::dot(math::cross(forward, wish), math::world::up<float>), math::dot(forward, wish));
            const float turn = math::clamp(angle, -turnSpeed * deltaSeconds, turnSpeed * deltaSeconds);
            transform.rotation = math::normalize(math::Quat::fromAxisAngle(math::world::up<float>, turn) * transform.rotation);
        }
        transform.location += transform.forward() * (speed * deltaSeconds);
        if (auto* view = cameraTransform(context))
            view->location = transform.location + m_cameraOffset;
    }

    void animate(aegis::scripting::ScriptContext& context) const
    {
        auto& registry = context.registry();
        auto& animator = context.get<animation::Animator>();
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
            animation::blendClips(registry, context.entity(), points, speed, fadeSeconds);
        }
        else if (!standing)
        {
            // Held until the fade is over: the clip faded from shares the speed, and its feet would step on the spot
            animator.speed = 0.0f;
            animation::crossFade(registry, context.entity(), stand, fadeSeconds);
        }
        else if (!fading)
        {
            animator.speed = 1.0f;
        }
    }

    // A foot has landed: the child named as the marker is at it
    void land(aegis::scripting::ScriptContext& context, std::string_view marker)
    {
        auto& registry = context.registry();
        for (const auto foot : registry.children(context.entity()))
        {
            if (registry.get<aegis::Name>(foot).name != marker)
                continue;
            aegis::particles::burst(registry, foot, dust);
            // Composed from the Transforms: the GlobalTransform is last frame's
            const auto place = aegis::world::globalFromTransforms(registry, foot).location();
            if (auto played = aegis::audio::playOneShot(registry, footstep, place); !played && !std::exchange(m_warned, true))
                aegis::log::warn("Runner on '{}' can't play its footstep: {}", context.get<aegis::Name>().name, aegis::audio::describe(played.error()));
            return;
        }
    }

    auto cameraTransform(aegis::scripting::ScriptContext& context) const -> aegis::Transform*
    {
        auto& registry = context.registry();
        const auto entity = context.find(camera);
        return entity && registry.has<aegis::Transform>(entity) ? &registry.get<aegis::Transform>(entity) : nullptr;
    }

    math::Float3 m_cameraOffset{ 0.0f };
    bool m_warned{ false };
};
}

namespace examples
{
auto registerRunner(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<Runner>(types, "Runner").and_then([](auto builder) {
        return builder.field("stand", &Runner::stand)
            .field("walk", &Runner::walk)
            .field("run", &Runner::run)
            .field("footstep", &Runner::footstep)
            .field("camera", &Runner::camera)
            .field("walkSpeed", &Runner::walkSpeed, { .min = 0.1, .step = 0.1, .unit = "m/s", .tooltip = "The speed the walk's feet hold still at" })
            .field("runSpeed", &Runner::runSpeed, { .min = 0.1, .step = 0.1, .unit = "m/s", .tooltip = "Above the walk's" })
            .field("acceleration", &Runner::acceleration)
            .field("turnSpeed", &Runner::turnSpeed)
            .field("fadeSeconds", &Runner::fadeSeconds)
            .field("dust", &Runner::dust)
            .field("speed", &Runner::speed)
            .state()
            .status();
    });
}
}
