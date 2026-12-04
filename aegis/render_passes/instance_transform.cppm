module;
#include "aegis/core/flags.h"

export module aegis.render_passes:instance_transform;
import std;
import aegis.math;

// How shaders, and InstanceStore, hold an instance's model matrix, and the transform both geometry paths draw it with.
// InstanceFlags belongs to the CPU/GPU contract of gpu_types.cppm; it lives here because GpuTransform holds it.

export namespace aegis::render_passes
{
/// @brief indirect_draw.slang's INSTANCE_* bits: InstanceData::flags.
enum class InstanceFlags : std::uint32_t
{
    None = 0,
    Mirrored = 1 << 0, // The model matrix has a negative determinant: its triangles wind the other way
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
///        whether it mirrors. Copy the members into InstanceData or StaticMeshConstants; the CPU-driven
///        path has no flags in its constants and picks a pipeline with the other front face instead.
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
}
