module;
#include "aegis/core/flags.h"

export module aegis.render_passes.scene:instance_transform;
import std;
import aegis.assets;
import aegis.math;

// How shaders, and InstanceStore, hold an instance's model matrix, the transform both geometry paths draw it with,
// and the world-space bounding sphere the CPU-driven path culls it by.
// InstanceFlags belongs to the CPU/GPU contract of gpu_types.cppm; it lives here because GpuTransform holds it.

export namespace aegis::render_passes
{
/// @brief indirect_draw.slang's INSTANCE_* bits: InstanceData::flags.
enum class InstanceFlags : std::uint32_t
{
    None = 0,
    Mirrored = 1 << 0, // The model matrix has a negative determinant: its triangles wind the other way
    Skinned = 1 << 1,  // Its mesh is deformed by GPU skinning (InstanceStore::skinning): culled as a whole, not by meshlet
};
AEGIS_FLAGS(InstanceFlags)
}

export namespace aegis::render_passes::detail
{
/// @brief The top three rows of 'model', each with its translation in .w: how shaders, and InstanceStore,
///        hold a model matrix.
[[nodiscard]] inline auto toModelRows(const math::Float4x4& model) -> math::Float3x4
{
    return math::Float3x4{ model };
}

/// @brief Whether two model matrices (Instance::model) are equal, element by element.
[[nodiscard]] constexpr auto sameModel(const math::Float3x4& a, const math::Float3x4& b) noexcept -> bool
{
    return a == b;
}

/// @brief A model matrix as shaders read it: its top three rows, the rows of its normal matrix, and
///        whether it mirrors. Copy the members into InstanceData or StaticMeshConstants. The flag flips the
///        bitangent of the tangent frame on both paths; for the winding, the CPU-driven path picks a pipeline
///        with the other front face and the GPU-driven mesh shader swaps two indices.
struct GpuTransform
{
    math::Float3x4 model = math::Float3x4::zero(); // Row r of the model matrix is model.row(r), translation in .w
    math::Float3 normalRow0;
    math::Float3 normalRow1;
    math::Float3 normalRow2;
    InstanceFlags flags{ InstanceFlags::None };
};

/// @brief The GpuTransform of a model matrix given by its top three rows (toModelRows). The normal matrix is
///        the inverse transpose of the upper 3x3; its rows are the columns of the inverse. A negative
///        determinant (a mirror, e.g. a scale of -1 on one axis) sets InstanceFlags::Mirrored.
[[nodiscard]] inline auto toGpuTransform(const math::Float3x4& rows) -> GpuTransform
{
    const math::Float3x3 linear{ rows };
    const auto normalMatrix = math::inverse(linear);
    return {
        .model = rows,
        .normalRow0 = normalMatrix.column(0),
        .normalRow1 = normalMatrix.column(1),
        .normalRow2 = normalMatrix.column(2),
        .flags = math::determinant(linear) < 0.0f ? InstanceFlags::Mirrored : InstanceFlags::None,
    };
}

/// @brief The row-major form of 'model' for shaders (see the overload taking its rows).
[[nodiscard]] inline auto toGpuTransform(const math::Float4x4& model) -> GpuTransform
{
    return toGpuTransform(toModelRows(model));
}

/// @brief The world-space bounding sphere of a mesh whose local sphere is 'local', drawn with the model matrix given
///        by its top three rows (toModelRows): the centre moves with the matrix, and the radius grows by the longest
///        column of its 3x3 part, so a scaled, rotated or mirrored instance's sphere still contains it.
///        The C++ twin of BoundingSphere::transform (modules/common.slang).
[[nodiscard]] inline auto worldBoundingSphere(const math::Float3x4& rows, const assets::BoundingSphere& local) -> assets::BoundingSphere
{
    const math::Float4 center{ local.center, 1.0f };
    const math::Float3x3 linear{ rows };
    const float scale = std::max({ math::length(linear.column(0)), math::length(linear.column(1)), math::length(linear.column(2)) });
    return {
        .center = { math::dot(rows.row(0), center), math::dot(rows.row(1), center), math::dot(rows.row(2), center) },
        .radius = local.radius * scale,
    };
}

/// @brief The world-space bounding sphere of 'local' drawn with 'model' (see the overload taking its rows).
[[nodiscard]] inline auto worldBoundingSphere(const math::Float4x4& model, const assets::BoundingSphere& local) -> assets::BoundingSphere
{
    return worldBoundingSphere(toModelRows(model), local);
}

/// @brief A skinned instance's joint palette (Instance::palette): per joint of 'skeleton', the joint's matrix in 'joints'
///        (animation::Pose::matrices, in the Pose entity's space) times its inverse bind matrix, as its top three rows
///        (toModelRows). It takes a vertex of the skinned mesh to where the joint moves it in the Pose entity's space, so
///        the bind pose's palette is the identity. 'joints' holds one matrix per joint of 'skeleton'.
[[nodiscard]] auto jointPalette(std::span<const math::Float4x4> joints, const assets::Skeleton& skeleton) -> std::vector<math::Float3x4>;

/// @brief The bounding sphere of a mesh skinned by 'skeleton' in the pose 'palette' (jointPalette), in the space the
///        palette moves its vertices to: one sphere around each joint that weights vertices, at the joint's bind position
///        moved by its palette matrix and with its radius (assets::Joint::radius) grown by the matrix's largest scale, and
///        a sphere around those. A vertex blends the joints it is weighted to, so it stays inside their spheres' hull.
///        'palette' holds one matrix per joint of 'skeleton'.
/// @return nullopt if no joint weights a vertex (every radius is 0).
[[nodiscard]] auto skinnedBoundingSphere(std::span<const math::Float3x4> palette, const assets::Skeleton& skeleton)
    -> std::optional<assets::BoundingSphere>;
}
