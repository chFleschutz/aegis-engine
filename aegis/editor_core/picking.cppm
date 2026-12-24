export module aegis.editor.core:picking;
import std;
import aegis.math;
import aegis.world;

export namespace aegis::editor
{
/// @brief A half line from 'origin' along the unit vector 'direction'.
struct Ray
{
    math::Float3 origin{ 0.0f };
    math::Float3 direction{ 0.0f, 1.0f, 0.0f };
};

/// @brief A sphere in world space; what a click picks an entity by.
struct Sphere
{
    math::Float3 center{ 0.0f };
    float radius{ 0.0f };
};

/// @brief An entity's bounding sphere, a candidate for a click in the viewport.
struct PickTarget
{
    StableId id;
    Sphere bounds;
};

/// @brief An entity's icon in the viewport (a light, a camera), in pixels: a click this near its center hits it.
struct PickIcon
{
    StableId id;
    math::Float2 position{ 0.0f };
    float radius{ 0.0f };
};

/// @brief 'local' (in a mesh's space) moved into world space by 'transform': the radius grows by its largest
///        scale (math::maxScale), so the sphere still holds the mesh.
[[nodiscard]] auto transformSphere(const Sphere& local, const math::Float4x4& transform) -> Sphere;

/// @brief The smallest sphere that holds both 'a' and 'b'.
[[nodiscard]] auto enclose(const Sphere& a, const Sphere& b) -> Sphere;

/// @brief The distance along 'ray' at which it enters 'sphere'; where it leaves if it starts inside, none if it misses.
[[nodiscard]] auto intersect(const Ray& ray, const Sphere& sphere) -> std::optional<float>;

/// @brief The target whose sphere 'ray' enters first, or none. A sphere the ray starts inside counts from where the ray
///        leaves it, so a mesh in front of the camera beats a large one around it; at an equal distance the smaller
///        sphere wins.
[[nodiscard]] auto pickNearest(const Ray& ray, std::span<const PickTarget> targets) -> std::optional<StableId>;

/// @brief The icon closest to 'cursor' among those it is within the radius of, or none.
[[nodiscard]] auto pickIcon(const math::Float2& cursor, std::span<const PickIcon> icons) -> std::optional<StableId>;

/// @brief 'cursor' on an image drawn at 'imageMin' with 'imageSize' (both in screen pixels), in the pixels of the
///        view of 'viewSize' that the image shows stretched over it; none when the cursor is outside the image.
[[nodiscard]] auto cursorInView(const math::Float2& cursor, const math::Float2& imageMin, const math::Float2& imageSize, const math::Float2& viewSize)
    -> std::optional<math::Float2>;
}
