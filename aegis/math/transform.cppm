module;

#include <cassert>

export module aegis.math:transform;

import std;
import :scalar;
import :vector;
import :matrix;
import :quaternion;

export namespace aegis::math
{
/// @brief The engine's world axes: right handed, x right, y forward, z up. Templates, for generic and double code;
///        float code names worldRight, worldForward and worldUp.
namespace world
{
template<std::floating_point T>
inline constexpr Vector<T, 3> right{ T{ 1 }, T{ 0 }, T{ 0 } };

template<std::floating_point T>
inline constexpr Vector<T, 3> forward{ T{ 0 }, T{ 1 }, T{ 0 } };

template<std::floating_point T>
inline constexpr Vector<T, 3> up{ T{ 0 }, T{ 0 }, T{ 1 } };
}

/// @brief The world axes in float
inline constexpr Vector<float, 3> worldRight = world::right<float>;
inline constexpr Vector<float, 3> worldForward = world::forward<float>;
inline constexpr Vector<float, 3> worldUp = world::up<float>;

/// @brief The forward direction of a rotation: world::forward rotated by `rotation`
template<std::floating_point T>
[[nodiscard]] constexpr auto forward(Quaternion<T> rotation) noexcept -> Vector<T, 3>
{
    return rotation * world::forward<T>;
}

/// @brief The right direction of a rotation: world::right rotated by `rotation`
template<std::floating_point T>
[[nodiscard]] constexpr auto right(Quaternion<T> rotation) noexcept -> Vector<T, 3>
{
    return rotation * world::right<T>;
}

/// @brief The up direction of a rotation: world::up rotated by `rotation`
template<std::floating_point T>
[[nodiscard]] constexpr auto up(Quaternion<T> rotation) noexcept -> Vector<T, 3>
{
    return rotation * world::up<T>;
}

/// @brief The rotation whose forward axis is `forward` and whose up axis is as near to `up` as it can be
/// @param forward Of any length. The zero vector gives the identity.
/// @param up Of any length. Along `forward` or zero, where it says nothing about the up axis, world::forward takes its
///           place, or world::right if `forward` is along that.
template<std::floating_point T>
[[nodiscard]] auto lookRotation(Vector<T, 3> forward, Vector<T, 3> up = world::up<T>) noexcept -> Quaternion<T>
{
    const Vector<T, 3> f = normalize(forward);
    if (f == Vector<T, 3>{})
        return Quaternion<T>::identity();

    Vector<T, 3> side = cross(f, normalize(up));
    for (const auto& axis : { world::forward<T>, world::right<T> })
    {
        if (!(length(side) > T{ 1e-6 }))
            side = cross(f, axis);
    }
    // From the up axis, not from `side`: a short `side` is too rough to be perpendicular to f
    const Vector<T, 3> u = normalize(cross(side, f));
    return normalize(Quaternion<T>::fromMatrix(Matrix<T, 3, 3>::fromColumns(cross(f, u), f, u)));
}

/// @brief Composes a transformation matrix from location, rotation and scale: scale first, then rotate, then move
template<std::floating_point T>
[[nodiscard]] constexpr auto transformMatrix(Vector<T, 3> location, Quaternion<T> rotation, Vector<T, 3> scale) noexcept
    -> Matrix<T, 4, 4>
{
    const Matrix<T, 3, 3> r = rotationMatrix(rotation);
    return Matrix<T, 4, 4>::fromColumns(
        Vector<T, 4>{ r.column(0) * scale.x, T{ 0 } },
        Vector<T, 4>{ r.column(1) * scale.y, T{ 0 } },
        Vector<T, 4>{ r.column(2) * scale.z, T{ 0 } },
        Vector<T, 4>{ location, T{ 1 } });
}

/// @brief The parts of a transformation matrix, as decomposeTRS returns them
template<std::floating_point T>
struct DecomposedTransform
{
    Vector<T, 3> location;
    Quaternion<T> rotation;
    Vector<T, 3> scale;
};

/// @brief Decomposes a transformation matrix into location, rotation and scale
/// @note A mirrored matrix (negative determinant) keeps its mirror as a negative x scale, so that
/// transformMatrix(location, rotation, scale) reproduces it. The rotation is always a unit quaternion; if an axis has
/// zero length the rotation is undefined and is the identity.
template<std::floating_point T>
[[nodiscard]] auto decomposeTRS(const Matrix<T, 4, 4>& matrix) noexcept -> DecomposedTransform<T>
{
    const Vector<T, 3> location{ matrix.column(3) };
    Vector<T, 3> scale{
        length(Vector<T, 3>{ matrix.column(0) }),
        length(Vector<T, 3>{ matrix.column(1) }),
        length(Vector<T, 3>{ matrix.column(2) }),
    };
    if (scale.x == T{ 0 } || scale.y == T{ 0 } || scale.z == T{ 0 })
        return { location, Quaternion<T>::identity(), scale };

    auto rotation = Matrix<T, 3, 3>{ matrix };
    rotation.setColumn(0, rotation.column(0) / scale.x);
    rotation.setColumn(1, rotation.column(1) / scale.y);
    rotation.setColumn(2, rotation.column(2) / scale.z);
    if (determinant(rotation) < T{ 0 })
    {
        scale.x = -scale.x;
        rotation.setColumn(0, -rotation.column(0));
    }
    return { location, normalize(Quaternion<T>::fromMatrix(rotation)), scale };
}

namespace detail
{
/// @brief The axes of a camera looking along `forward` with its up side towards `up`: sideways, up and forward, each
///        of length 1 and perpendicular to the others
template<std::floating_point T>
struct ViewAxes
{
    Vector<T, 3> side;
    Vector<T, 3> up;
    Vector<T, 3> forward;
};

template<std::floating_point T>
[[nodiscard]] auto viewAxes(Vector<T, 3> forward, Vector<T, 3> up) noexcept -> ViewAxes<T>
{
    const Vector<T, 3> f = normalize(forward);
    Vector<T, 3> side = cross(f, up);
    if (!(length(side) > T{ 1e-6 })) // `up` gives no sideways axis: take a world axis that does
        side = cross(f, abs(dot(f, world::up<T>)) < T{ 0.9 } ? world::up<T> : world::forward<T>);
    const Vector<T, 3> s = normalize(side);
    return { .side = s, .up = cross(s, f), .forward = f };
}
}

/// @brief An upper bound of how much `linear` lengthens a vector, so of how much it grows a sphere's radius
/// @note It is the longest column, the exact value, while the columns are perpendicular (a rotation and a scale, mirrored
///       or not). With shear a vector can grow more than any column, and this can be up to about a third too large.
template<std::floating_point T>
[[nodiscard]] auto maxScale(const Matrix<T, 3, 3>& linear) noexcept -> T
{
    // The square of the largest scale is the largest eigenvalue of transpose(linear) * linear, which is at most the
    // largest sum of absolute values in a row (Gershgorin)
    const Vector<T, 3> x = linear.column(0);
    const Vector<T, 3> y = linear.column(1);
    const Vector<T, 3> z = linear.column(2);
    const T xy = std::abs(dot(x, y));
    const T xz = std::abs(dot(x, z));
    const T yz = std::abs(dot(y, z));
    return std::sqrt(std::max({ dot(x, x) + xy + xz, dot(y, y) + xy + yz, dot(z, z) + xz + yz }));
}

/// @brief Builds a right handed view matrix for a camera at `location` looking along `forward`, with its up side
///        towards `up`
/// @param up Of about unit length; it need not be perpendicular to `forward`. Along `forward`, where it gives no
///           sideways axis, a world axis takes its place.
template<std::floating_point T>
[[nodiscard]] auto viewMatrix(Vector<T, 3> location, Vector<T, 3> forward, Vector<T, 3> up) noexcept -> Matrix<T, 4, 4>
{
    const auto [s, u, f] = detail::viewAxes(forward, up);
    return Matrix<T, 4, 4>::fromRows(
        Vector<T, 4>{ s, -dot(s, location) },
        Vector<T, 4>{ u, -dot(u, location) },
        Vector<T, 4>{ -f, dot(f, location) },
        Vector<T, 4>{ T{ 0 }, T{ 0 }, T{ 0 }, T{ 1 } });
}

/// @brief Builds the inverse of viewMatrix(location, forward, up): the camera's own transform
template<std::floating_point T>
[[nodiscard]] auto inverseViewMatrix(Vector<T, 3> location, Vector<T, 3> forward, Vector<T, 3> up) noexcept -> Matrix<T, 4, 4>
{
    const auto [s, u, f] = detail::viewAxes(forward, up);
    return Matrix<T, 4, 4>::fromColumns(
        Vector<T, 4>{ s, T{ 0 } },
        Vector<T, 4>{ u, T{ 0 } },
        Vector<T, 4>{ -f, T{ 0 } },
        Vector<T, 4>{ location, T{ 1 } });
}

/// @brief viewMatrix of a level camera: with world::up as up
/// @note `forward` must not be parallel to world::up (asserted): a level camera has no sideways axis then. Pass the
///       camera's own up where it may look straight up or down.
template<std::floating_point T>
[[nodiscard]] auto viewMatrix(Vector<T, 3> location, Vector<T, 3> forward) noexcept -> Matrix<T, 4, 4>
{
    assert(length(cross(normalize(forward), world::up<T>)) > T{ 1e-6 } && "viewMatrix: forward is parallel to world::up (z); pass the camera's up");
    return viewMatrix(location, forward, world::up<T>);
}

/// @brief Builds the inverse of viewMatrix(location, forward): the level camera's own transform
/// @note `forward` must not be parallel to world::up (asserted), as for viewMatrix.
template<std::floating_point T>
[[nodiscard]] auto inverseViewMatrix(Vector<T, 3> location, Vector<T, 3> forward) noexcept -> Matrix<T, 4, 4>
{
    assert(length(cross(normalize(forward), world::up<T>)) > T{ 1e-6 } && "inverseViewMatrix: forward is parallel to world::up (z); pass the camera's up");
    return inverseViewMatrix(location, forward, world::up<T>);
}

/// @brief The depth `perspective` and `orthographic` give a point on the near plane, after the divide by w
/// @note Depth runs backwards, from 1 at the near plane to 0 at the far one: the divide crowds distant points together
///       at the far plane's depth, and a float tells them apart only near 0 (docs/adr/0022-depth-is-reversed.md).
///       Compare depths through the names built on these two (aegis/render_passes/depth.cppm,
///       shaders/modules/depth.slang) rather than with < or std::min: they say which end is near
inline constexpr float nearDepth{ 1.0f };
/// @brief The depth `perspective` and `orthographic` give a point on the far plane; what a depth target is cleared to
inline constexpr float farDepth{ 0.0f };

/// @brief A right handed perspective projection into Vulkan clip space: depth nearDepth at `near` to farDepth at `far`,
/// y down
/// @param fovY The vertical field of view in radians
/// @param aspect Width over height
template<std::floating_point T>
[[nodiscard]] auto perspective(T fovY, T aspect, T near, T far) noexcept -> Matrix<T, 4, 4>
{
    const T tanHalfFovY = std::tan(fovY / T{ 2 });
    auto projection = Matrix<T, 4, 4>::zero();
    projection[0, 0] = T{ 1 } / (aspect * tanHalfFovY);
    projection[1, 1] = T{ -1 } / tanHalfFovY;
    projection[2, 2] = near / (far - near);
    projection[2, 3] = (far * near) / (far - near);
    projection[3, 2] = T{ -1 };
    return projection;
}

/// @brief A right handed orthographic projection of a box centred on the view axis into Vulkan clip space: x in
/// [-halfWidth, halfWidth], y in [-halfHeight, halfHeight] (flipped to y down), depth nearDepth at `near` to farDepth
/// at `far`
template<std::floating_point T>
[[nodiscard]] constexpr auto orthographic(T halfWidth, T halfHeight, T near, T far) noexcept -> Matrix<T, 4, 4>
{
    auto projection = Matrix<T, 4, 4>::identity();
    projection[0, 0] = T{ 1 } / halfWidth;
    projection[1, 1] = T{ -1 } / halfHeight;
    projection[2, 2] = T{ 1 } / (far - near);
    projection[2, 3] = far / (far - near);
    return projection;
}
}
