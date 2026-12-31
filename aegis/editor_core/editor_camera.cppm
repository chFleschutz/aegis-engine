export module aegis.editor.core:editor_camera;
import std;
import aegis.math;
import :picking;

export namespace aegis::editor
{
/// @brief The input the editor camera follows this frame, gathered by the viewport. Each mode moves the camera
///        only while its flag is set; the wheel dollies, or changes the speed while flying.
struct CameraInput
{
    /// @brief Cursor movement in pixels, x to the right and y down.
    math::Float2 cursorDelta{ 0.0f };
    /// @brief Wheel steps, positive away from the user.
    float wheel{ 0.0f };
    /// @brief Fly direction in camera space, each axis -1 to 1: x right (D/A), y forward (W/S), z up (E/Q).
    math::Float3 move{ 0.0f };
    /// @brief RMB held: look around and move.
    bool fly{ false };
    /// @brief Alt + LMB: turn around the pivot.
    bool orbit{ false };
    /// @brief MMB: move the camera and the pivot in the view plane.
    bool pan{ false };
};

/// @brief Whether 'input' moves the flying camera by more than the cursor: a fly key (WASD/QE) or a wheel step, which
///        changes the speed while flying.
[[nodiscard]] auto hasFlyInput(const CameraInput& input) -> bool;

/// @brief Tells a right click on the viewport from a fly. The right press flies the camera at once; its release counts as
///        a click when the cursor stayed within the drag threshold of where it was pressed and no fly input (hasFlyInput)
///        came while the button was held. No timer: a slow click is still a click, and a held button with only a fly
///        key is a fly.
class FlyClick
{
public:
    /// @brief The right button went down at 'cursor' (pixels).
    void press(const math::Float2& cursor);
    /// @brief A frame with the button held since press: the cursor is at 'cursor', 'input' is the frame's camera input.
    void hold(const math::Float2& cursor, const CameraInput& input);
    /// @brief Whether the button released now makes a click: pressed, never farther than 'threshold' pixels from where it
    ///        was pressed and no fly input since. Forgets the press.
    [[nodiscard]] auto release(float threshold) -> bool;

private:
    std::optional<math::Float2> m_pressedAt;
    float m_travel{ 0.0f }; // The farthest the cursor got from m_pressedAt
    bool m_flew{ false };
};

/// @brief A rectangle in a view's ndc (-1 to 1, y up).
struct NdcRect
{
    math::Float2 min{ 0.0f };
    math::Float2 max{ 0.0f };
};

/// @brief The editor's camera. It belongs to the editor, never to a world, so it can't end up in a scene file
///        or be moved by a script. It looks at a pivot `distance()` ahead, which orbiting turns around and
///        dollying approaches. Z is up; yaw 0 looks along +Y.
class EditorCamera
{
public:
    /// @brief Radians the camera turns per pixel of cursor movement.
    static constexpr float turnRate{ 0.004f };
    /// @brief The least distance to the pivot of any camera.
    static constexpr float minDistance{ 0.05f };

    EditorCamera();

    /// @brief Moves the camera to 'position', looking along 'forward', with the pivot 'distance' ahead.
    void lookAlong(const math::Float3& position, const math::Float3& forward, float distance = 10.0f);
    /// @brief Moves the camera back along its view direction until the sphere fills about the view.
    void focus(const math::Float3& center, float radius);
    /// @brief Turns the camera around its pivot to look along 'forward'; the pivot and the distance stay. Straight up
    ///        or down keeps the yaw (and stops short of vertical, as the pitch always does).
    void orbitToward(const math::Float3& forward);
    /// @brief Applies a frame of input. Flying moves 'speed()' units per second, faster with the wheel.
    void update(const CameraInput& input, float deltaSeconds);

    [[nodiscard]] auto position() const -> math::Float3 { return m_position; }
    [[nodiscard]] auto pivot() const -> math::Float3 { return m_position + forward() * m_distance; }
    [[nodiscard]] auto distance() const -> float { return m_distance; }
    [[nodiscard]] auto yaw() const -> float { return m_yaw; }
    [[nodiscard]] auto pitch() const -> float { return m_pitch; }
    [[nodiscard]] auto forward() const -> math::Float3;
    [[nodiscard]] auto right() const -> math::Float3;
    [[nodiscard]] auto up() const -> math::Float3;

    /// @brief Units per second while flying; the wheel scales it while flying.
    [[nodiscard]] auto speed() const -> float { return m_speed; }
    void setSpeed(float speed) { m_speed = speed; }

    /// @brief Vertical field of view in radians.
    float fov{ math::radians(60.0f) };
    float near{ 0.1f };
    float far{ 1000.0f };
    /// @brief The closest the wheel dollies to the pivot, minDistance or more.
    float closest{ minDistance };

    /// @brief The world-to-view matrix (right handed, looking along -Z in view space).
    [[nodiscard]] auto view() const -> math::Float4x4;
    /// @brief The perspective projection with depth 1 at `near` to 0 at `far` and Vulkan's flipped y, as the renderer uses.
    [[nodiscard]] auto projection(float aspect) const -> math::Float4x4;
    /// @brief The ray through 'ndc' (-1 to 1, y up) of a view with 'aspect' (width / height).
    [[nodiscard]] auto ray(const math::Float2& ndc, float aspect) const -> Ray;
    /// @brief Where 'point' lands in the view, in ndc (y up); none behind the camera.
    [[nodiscard]] auto project(const math::Float3& point, float aspect) const -> std::optional<math::Float2>;
    /// @brief The rectangle 'sphere' covers in the view, in ndc (y up), exact under the perspective; none unless the
    ///        whole sphere is beyond the near plane.
    [[nodiscard]] auto projectSphere(const Sphere& sphere, float aspect) const -> std::optional<NdcRect>;

private:
    math::Float3 m_position{ 0.0f };
    float m_yaw{ 0.0f };
    float m_pitch{ 0.0f };
    float m_distance{ 10.0f };
    float m_speed{ 5.0f };
};

/// @brief One end of a world axis in the navigation gizmo, as 'camera' sees it.
struct NavigationAxis
{
    /// @brief The axis end in world space: a unit vector along X, Y or Z.
    math::Float3 direction{ 0.0f };
    /// @brief 0, 1 or 2 for X, Y or Z.
    int axis{ 0 };
    bool positive{ true };
    /// @brief Where the end is drawn, from the gizmo's center, in gizmo radii: x right and y down, length 1 at most.
    math::Float2 offset{ 0.0f };
    /// @brief How far the end points toward the viewer, -1 to 1.
    float depth{ 0.0f };
};

/// @brief The six ends of the world axes as 'camera' sees them, the farthest first, so drawing them in order puts
///        the nearest on top.
[[nodiscard]] auto navigationAxes(const EditorCamera& camera) -> std::array<NavigationAxis, 6>;

/// @brief The end of 'axes' (as navigationAxes orders them) whose disc of 'discRadius' holds 'cursor', both in gizmo radii
///        from its center: the nearest to the viewer where discs overlap; none off every disc.
[[nodiscard]] auto pickNavigationAxis(std::span<const NavigationAxis> axes, const math::Float2& cursor, float discRadius) -> std::optional<NavigationAxis>;

/// @brief The range gridSpacing keeps the viewport grid's spacing in, in meters.
inline constexpr float minGridSpacing = 0.01f;
inline constexpr float maxGridSpacing = 10000.0f;

/// @brief The viewport grid's spacing for a camera 'distance' meters from its plane (either side): the power of ten that
///        puts the camera between 10 (included) and 100 spacings away, so the grid reads from close up and far away,
///        within minGridSpacing and maxGridSpacing.
[[nodiscard]] auto gridSpacing(float distance) -> float;
}
