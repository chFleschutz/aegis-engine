module aegis.render_passes;
import std;
import aegis.math;

namespace aegis::render_passes::detail
{
auto viewDepth(const math::Float4x4& view, const math::Float3& point) -> float
{
    return -(view * math::Float4{ point, 1.0f }).z;
}

auto sortBackToFront(std::span<DepthSortedDraw> draws) -> void
{
    std::ranges::stable_sort(draws, std::ranges::greater{}, &DepthSortedDraw::depth);
}
}
