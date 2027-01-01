#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;
namespace physics = aegis::physics;

namespace examples
{
constexpr auto up = math::worldUp;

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

static auto horizontal(const math::Float3& v) -> math::Float3
{
    return v - up * math::dot(v, up);
}

// 'from' moved towards 'to' by at most 'distance'
static auto moveTowards(const math::Float3& from, const math::Float3& to, float distance) -> math::Float3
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
class FirstPersonController : public aegis::Script
{
public:
    // Speeds in meters per second, accelerations in meters per second squared
    AEGIS_FIELD(camera) aegis::EntityRef camera;                    // The child entity that looks up and down
    AEGIS_FIELD(mouseSensitivity) float mouseSensitivity{ 0.002f }; // Radians per unit the cursor moves
    AEGIS_FIELD(lookSpeed) float lookSpeed{ 3.0f };                 // Radians per second with the stick pushed all the way
    AEGIS_FIELD(walkSpeed) float walkSpeed{ 5.0f };
    AEGIS_FIELD(sprintSpeed) float sprintSpeed{ 8.0f };
    AEGIS_FIELD(acceleration) float acceleration{ 60.0f };
    AEGIS_FIELD(airAcceleration) float airAcceleration{ 20.0f }; // Towards the input in the air, where no input keeps the speed
    AEGIS_FIELD(jumpSpeed) float jumpSpeed{ 5.0f };              // The take-off speed of every jump
    AEGIS_FIELD(airJumps) std::int32_t airJumps{ 1 };            // How many more jumps it has in the air
    AEGIS_FIELD(wallRunSeconds) float wallRunSeconds{ 2.0f };    // How long it runs along walls before it has to touch the ground again
    AEGIS_FIELD(wallRunMinSpeed) float wallRunMinSpeed{ 3.0f };  // The least speed along a wall that keeps it there
    AEGIS_FIELD(wallJumpSpeed) float wallJumpSpeed{ 5.0f };      // How fast a jump off a wall pushes away from it
    AEGIS_FIELD(slideHeight) float slideHeight{ 0.9f };          // The capsule's height while sliding, in meters
    AEGIS_FIELD(slideDeceleration) float slideDeceleration{ 3.0f };
    AEGIS_FIELD(crouchSpeed) float crouchSpeed{ 2.0f }; // What a slide decays to while the input still moves it

    // State, so a save game made in the middle of a move restores it
    AEGIS_FIELD(airJumpsUsed, .state = true) std::int32_t airJumpsUsed{ 0 };
    AEGIS_FIELD(wallRunTime, .state = true) float wallRunTime{ 0.0f }; // Seconds on walls since it was last on the ground
    AEGIS_FIELD(wallRunning, .state = true) bool wallRunning{ false };
    AEGIS_FIELD(sliding, .state = true) bool sliding{ false };               // The capsule has slideHeight
    AEGIS_FIELD(gravityFactor, .state = true) float gravityFactor{ 1.0f };   // The controller's before the wall run
    AEGIS_FIELD(standingHeight, .state = true) float standingHeight{ 0.0f }; // The controller's before the slide

    // No `needs`: without its CharacterController it still has to give the cursor back in onDestroy
    void onCreate() override
    {
        if (!entity().has<aegis::CharacterController>())
            aegis::log::warn("FirstPersonController on '{}' has no CharacterController to drive", entity().name());
        if (!cameraTransform())
            aegis::log::warn("FirstPersonController on '{}' has no camera with a Transform to look with", entity().name());
        captureCursor(true);
    }

    void onUpdate(float deltaSeconds) override
    {
        if (input().action("Pause").pressed()) // Gives the cursor back, to leave the window, and takes it again
            captureCursor(!m_cursorCaptured);

        // The sticks are a rate, the mouse a distance
        auto look = math::Float2{ input().axis("LookX"), input().axis("LookY") } * (lookSpeed * deltaSeconds);
        if (m_cursorCaptured)
        {
            const auto [x, y] = input().cursorDelta();
            look += math::Float2{ static_cast<float>(x), -static_cast<float>(y) } * mouseSensitivity;
        }

        // A turn to the right is a negative one around the up axis
        auto& transform = entity().get<aegis::Transform>();
        transform.rotation = math::normalize(math::Quat::fromAxisAngle(up, -look.x) * transform.rotation);
        if (auto* view = cameraTransform())
        {
            const float pitch = math::clamp(math::eulerAngles(view->rotation).x + look.y, -maxPitch, maxPitch);
            view->rotation = math::Quat::fromAxisAngle(math::worldRight, pitch);
        }
    }

    void onFixedUpdate(float stepSeconds) override
    {
        if (!entity().has<aegis::CharacterController>())
            return;
        auto& controller = entity().get<aegis::CharacterController>();
        const auto ground = physics::characterGround(entity());
        const auto velocity = physics::linearVelocity(entity());
        if (!ground || !velocity)
            return;

        // Its own velocity: on the ground, the ground's comes on top of the one it asks for
        auto walk = horizontal(controller.grounded ? *velocity - ground->velocity : *velocity);
        if (controller.grounded)
        {
            airJumpsUsed = 0;
            wallRunTime = 0.0f;
        }

        const auto& transform = entity().get<aegis::Transform>();
        auto wish = horizontal(transform.right() * input().axis("MoveX") + transform.forward() * input().axis("MoveY"));
        if (math::length(wish) > 1.0f)
            wish = math::normalize(wish); // A diagonal is no faster
        const bool sprinting = input().action("Sprint").down();

        updateSlide(controller, sprinting && math::length(walk) > walkSpeed);
        const auto wall = findWall(controller, walk, wish);
        updateWallRun(controller, wall.has_value(), stepSeconds);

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
        if (input().action("Jump").pressed())
            jump(controller, walk, wall);
    }

    void onDestroy() override { captureCursor(false); }

private:
    void captureCursor(bool captured)
    {
        setCursorMode(captured ? aegis::CursorMode::Captured : aegis::CursorMode::Normal);
        m_cursorCaptured = captured;
    }

    auto cameraTransform() const -> aegis::Transform* { return find(camera).tryGet<aegis::Transform>(); }

    // From the ground, off the wall it runs along, or in the air while it has jumps left
    void jump(aegis::CharacterController& controller, const math::Float3& walk, const std::optional<math::Float3>& wall)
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
        physics::setLinearVelocity(entity(), controller.desiredVelocity + up * jumpSpeed);
    }

    // Lowers the capsule when Crouch goes down at a sprint, and raises it once Crouch is up and there is room
    void updateSlide(aegis::CharacterController& controller, bool fast)
    {
        const bool crouch = input().action("Crouch").down();
        if (!sliding && crouch && fast && controller.grounded)
        {
            const float height = controller.height;
            if (resize(controller, slideHeight))
            {
                standingHeight = height;
                sliding = true;
            }
        }
        else if (sliding && !crouch && resize(controller, standingHeight))
            sliding = false;
    }

    // Changes the capsule's height, the camera staying as far below its top. False when it doesn't fit.
    auto resize(aegis::CharacterController& controller, float height) const -> bool
    {
        const float rise = height - controller.height;
        if (!physics::resizeCharacter(entity(), controller.radius, height))
            return false;
        if (auto* view = cameraTransform())
            view->location += up * rise;
        return true;
    }

    // The normal of a wall it can run along: it touches one in the air, isn't leaving it, isn't steered away from it and is
    // fast enough along it
    auto findWall(const aegis::CharacterController& controller, const math::Float3& walk, const math::Float3& wish) const
        -> std::optional<math::Float3>
    {
        if (controller.grounded || wallRunTime >= wallRunSeconds)
            return std::nullopt;
        for (const auto& contact : physics::characterContacts(entity()))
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
    void updateWallRun(aegis::CharacterController& controller, bool onWall, float stepSeconds)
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
            physics::setLinearVelocity(entity(), math::Float3{ 0.0f });
        }
        wallRunTime += stepSeconds;
    }

    void stopWallRun(aegis::CharacterController& controller)
    {
        if (wallRunning)
            controller.gravityFactor = gravityFactor;
        wallRunning = false;
    }

    bool m_cursorCaptured{ false };
};

void registerFirstPerson(aegis::GameTypes& types)
{
    types.script<FirstPersonController>("FirstPersonController");
}
}
