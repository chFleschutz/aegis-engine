import std;
import aegis.game;
import aegis.platform; // The cursor modes, which aegis.game doesn't name

namespace math = aegis::math;
namespace physics = aegis::physics;

namespace
{
constexpr auto up = math::world::up<float>;

// How level a contact's normal is to count as a wall's: the most of it along the up axis
constexpr float wallTilt{ 0.2f };
// The speed that keeps the character on the wall it runs along, in meters per second: a wall it doesn't move into is no
// contact
constexpr float wallPress{ 1.0f };
// The speed away from a wall, in meters per second, at which the character is leaving it: it jumped off
constexpr float wallLeaveSpeed{ 0.5f };
// How much of the input, from 0 to 1, points away from a wall to let go of it
constexpr float wallSteerAway{ 0.5f };
// How far the camera looks up and down, in radians: short of straight up, where the yaw would flip
constexpr float maxPitch{ 1.5f };

auto horizontal(const math::Float3& v) -> math::Float3
{
    return v - up * math::dot(v, up);
}

// 'from' moved towards 'to' by at most 'distance'
auto moveTowards(const math::Float3& from, const math::Float3& to, float distance) -> math::Float3
{
    const auto offset = to - from;
    const float length = math::length(offset);
    return length <= distance ? to : from + offset * (distance / length);
}

/// @brief Moves its entity's CharacterController the way a first-person game does: it looks with the mouse and the axes
///        LookX and LookY, walks along the entity's own axes by MoveX and MoveY, sprints while Sprint is down, jumps on
///        Jump on the ground and in the air, runs along walls and slides on Crouch
///
/// The entity's rotation is the yaw and its child camera's the pitch. The walk keeps its momentum: each step starts from
/// the velocity the last one left the character with, so a wall takes its speed and a jump pad's push lasts.
class FirstPersonController : public aegis::scripting::Script
{
public:
    // Registered fields: speeds in meters per second, accelerations in meters per second squared
    aegis::EntityRef camera;          // The child entity that looks up and down
    float mouseSensitivity{ 0.002f }; // Radians per unit the cursor moves
    float lookSpeed{ 3.0f };          // Radians per second with the stick pushed all the way
    float walkSpeed{ 5.0f };
    float sprintSpeed{ 8.0f };
    float acceleration{ 60.0f };
    float airAcceleration{ 20.0f }; // Towards the input in the air, where no input keeps the speed
    float jumpSpeed{ 5.0f };        // The take-off speed of every jump
    std::int32_t airJumps{ 1 };     // How many more jumps it has in the air
    float wallRunSeconds{ 2.0f };   // How long it runs along walls before it has to touch the ground again
    float wallRunMinSpeed{ 3.0f };  // The least speed along a wall that keeps it there
    float wallJumpSpeed{ 5.0f };    // How fast a jump off a wall pushes away from it
    float slideHeight{ 0.9f };      // The capsule's height while sliding, in meters
    float slideDeceleration{ 3.0f };
    float crouchSpeed{ 2.0f }; // What a slide decays to while the input still moves it

    // State fields, so a save game made in the middle of a move restores it
    std::int32_t airJumpsUsed{ 0 };
    float wallRunTime{ 0.0f }; // Seconds on walls since it was last on the ground
    bool wallRunning{ false };
    bool sliding{ false };        // The capsule has slideHeight
    float gravityFactor{ 1.0f };  // The controller's before the wall run
    float standingHeight{ 0.0f }; // The controller's before the slide

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!context.has<physics::CharacterController>())
            aegis::log::warn("FirstPersonController on '{}' has no CharacterController to drive", context.get<aegis::Name>().name);
        if (!cameraTransform(context))
            aegis::log::warn("FirstPersonController on '{}' has no camera with a Transform to look with", context.get<aegis::Name>().name);
        captureCursor(context, true);
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float deltaSeconds) override
    {
        const auto& input = context.input();
        if (input.action("Pause").pressed()) // Gives the cursor back, to leave the window, and takes it again
            captureCursor(context, !m_cursorCaptured);

        // The sticks are a rate, the mouse a distance
        auto look = math::Float2{ input.axis("LookX"), input.axis("LookY") } * (lookSpeed * deltaSeconds);
        if (m_cursorCaptured)
        {
            const auto [x, y] = input.cursorDelta();
            look += math::Float2{ static_cast<float>(x), -static_cast<float>(y) } * mouseSensitivity;
        }

        // A turn to the right is a negative one around the up axis
        auto& transform = context.get<aegis::Transform>();
        transform.rotation = math::normalize(math::Quat::fromAxisAngle(up, -look.x) * transform.rotation);
        if (auto* view = cameraTransform(context))
        {
            const float pitch = math::clamp(math::eulerAngles(view->rotation).x + look.y, -maxPitch, maxPitch);
            view->rotation = math::Quat::fromAxisAngle(math::world::right<float>, pitch);
        }
    }

    void onFixedUpdate(aegis::scripting::ScriptContext& context, float stepSeconds) override
    {
        if (!context.has<physics::CharacterController>())
            return;
        auto& registry = context.registry();
        auto& controller = context.get<physics::CharacterController>();
        const auto ground = physics::characterGround(registry, context.entity());
        const auto velocity = physics::linearVelocity(registry, context.entity());
        if (!ground || !velocity)
            return;

        // Its own velocity: on the ground, the ground's comes on top of the one it asks for
        auto walk = horizontal(controller.grounded ? *velocity - ground->velocity : *velocity);
        if (controller.grounded)
        {
            airJumpsUsed = 0;
            wallRunTime = 0.0f;
        }

        const auto& input = context.input();
        const auto& transform = context.get<aegis::Transform>();
        auto wish = horizontal(transform.right() * input.axis("MoveX") + transform.forward() * input.axis("MoveY"));
        if (math::length(wish) > 1.0f)
            wish = math::normalize(wish); // A diagonal is no faster
        const bool sprinting = input.action("Sprint").down();

        updateSlide(context, controller, sprinting && math::length(walk) > walkSpeed);
        const auto wall = findWall(context, controller, walk, wish);
        updateWallRun(context, controller, wall.has_value(), stepSeconds);

        float speed = sprinting ? sprintSpeed : walkSpeed;
        float change = controller.grounded ? acceleration : airAcceleration;
        if (sliding && controller.grounded)
        {
            speed = crouchSpeed;
            change = slideDeceleration;
        }
        auto target = wish * speed;
        if (wall)
            target -= *wall * math::dot(target, *wall);
        if (controller.grounded || math::length(wish) > 0.0f)
            walk = moveTowards(walk, target, change * stepSeconds);

        controller.desiredVelocity = walk;
        if (wall)
            controller.desiredVelocity -= *wall * wallPress;
        if (input.action("Jump").pressed())
            jump(context, controller, walk, wall);
    }

    void onDestroy(aegis::scripting::ScriptContext& context) override { captureCursor(context, false); }

private:
    void captureCursor(aegis::scripting::ScriptContext& context, bool captured)
    {
        context.setCursorMode(captured ? aegis::platform::CursorMode::Disabled : aegis::platform::CursorMode::Normal);
        m_cursorCaptured = captured;
    }

    auto cameraTransform(aegis::scripting::ScriptContext& context) const -> aegis::Transform*
    {
        auto& registry = context.registry();
        const auto entity = context.find(camera);
        return entity && registry.has<aegis::Transform>(entity) ? &registry.get<aegis::Transform>(entity) : nullptr;
    }

    // From the ground, off the wall it runs along, or in the air while it has jumps left
    void jump(aegis::scripting::ScriptContext& context, physics::CharacterController& controller, const math::Float3& walk, const std::optional<math::Float3>& wall)
    {
        if (controller.grounded)
        {
            controller.desiredVelocity += up * jumpSpeed;
            return;
        }
        if (wall)
        {
            stopWallRun(controller);
            controller.desiredVelocity = walk + *wall * wallJumpSpeed;
        }
        else if (airJumpsUsed < airJumps)
            ++airJumpsUsed;
        else
            return;
        // In the air desiredVelocity moves it only across the up axis
        physics::setLinearVelocity(context.registry(), context.entity(), controller.desiredVelocity + up * jumpSpeed);
    }

    // Lowers the capsule when Crouch goes down at a sprint, and raises it once Crouch is up and there is room
    void updateSlide(aegis::scripting::ScriptContext& context, physics::CharacterController& controller, bool fast)
    {
        const bool crouch = context.input().action("Crouch").down();
        if (!sliding && crouch && fast && controller.grounded)
        {
            const float height = controller.height;
            if (resize(context, controller, slideHeight))
            {
                standingHeight = height;
                sliding = true;
            }
        }
        else if (sliding && !crouch && resize(context, controller, standingHeight))
            sliding = false;
    }

    // Changes the capsule's height, the camera staying as far below its top. False when it doesn't fit.
    auto resize(aegis::scripting::ScriptContext& context, physics::CharacterController& controller, float height) const -> bool
    {
        const float rise = height - controller.height;
        if (!physics::resizeCharacter(context.registry(), context.entity(), controller.radius, height))
            return false;
        if (auto* view = cameraTransform(context))
            view->location += up * rise;
        return true;
    }

    // The normal of a wall it can run along: it touches one in the air, isn't leaving it, isn't steered away from it and is
    // fast enough along it
    auto findWall(aegis::scripting::ScriptContext& context, const physics::CharacterController& controller, const math::Float3& walk, const math::Float3& wish) const
        -> std::optional<math::Float3>
    {
        if (controller.grounded || wallRunTime >= wallRunSeconds)
            return std::nullopt;
        for (const auto& contact : physics::characterContacts(context.registry(), context.entity()))
        {
            if (std::abs(math::dot(contact.normal, up)) > wallTilt)
                continue;
            const auto normal = math::normalize(horizontal(contact.normal));
            const float leaving = math::dot(walk, normal);
            if (leaving < wallLeaveSpeed && math::dot(wish, normal) < wallSteerAway && math::length(walk - normal * leaving) >= wallRunMinSpeed)
                return normal;
        }
        return std::nullopt;
    }

    // Without gravity, and without the speed it rose or fell with, it keeps its height along the wall
    void updateWallRun(aegis::scripting::ScriptContext& context, physics::CharacterController& controller, bool onWall, float stepSeconds)
    {
        if (!onWall)
        {
            stopWallRun(controller);
            return;
        }
        if (!wallRunning)
        {
            wallRunning = true;
            gravityFactor = std::exchange(controller.gravityFactor, 0.0f);
            // The part across the up axis is desiredVelocity's
            physics::setLinearVelocity(context.registry(), context.entity(), math::Float3{ 0.0f });
        }
        wallRunTime += stepSeconds;
    }

    void stopWallRun(physics::CharacterController& controller)
    {
        if (wallRunning)
            controller.gravityFactor = gravityFactor;
        wallRunning = false;
    }

    bool m_cursorCaptured{ false };
};
}

namespace examples
{
auto registerFirstPerson(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    using Controller = FirstPersonController;
    return aegis::scripting::registerScript<Controller>(types, "FirstPersonController").and_then([](auto builder) {
        return builder.field("camera", &Controller::camera)
            .field("mouseSensitivity", &Controller::mouseSensitivity)
            .field("lookSpeed", &Controller::lookSpeed)
            .field("walkSpeed", &Controller::walkSpeed)
            .field("sprintSpeed", &Controller::sprintSpeed)
            .field("acceleration", &Controller::acceleration)
            .field("airAcceleration", &Controller::airAcceleration)
            .field("jumpSpeed", &Controller::jumpSpeed)
            .field("airJumps", &Controller::airJumps)
            .field("wallRunSeconds", &Controller::wallRunSeconds)
            .field("wallRunMinSpeed", &Controller::wallRunMinSpeed)
            .field("wallJumpSpeed", &Controller::wallJumpSpeed)
            .field("slideHeight", &Controller::slideHeight)
            .field("slideDeceleration", &Controller::slideDeceleration)
            .field("crouchSpeed", &Controller::crouchSpeed)
            .field("airJumpsUsed", &Controller::airJumpsUsed)
            .state()
            .field("wallRunTime", &Controller::wallRunTime)
            .state()
            .field("wallRunning", &Controller::wallRunning)
            .state()
            .field("sliding", &Controller::sliding)
            .state()
            .field("gravityFactor", &Controller::gravityFactor)
            .state()
            .field("standingHeight", &Controller::standingHeight)
            .state()
            .status();
    });
}
}
