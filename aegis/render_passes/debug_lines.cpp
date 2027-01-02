module;
#include <cassert>

module aegis.render_passes;
import std;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
namespace
{
// Segments the buffer holds before it first grows
constexpr std::uint32_t initialSegmentCapacity{ 256 };
// A segment's quad: two triangles (debug_lines.slang)
constexpr std::uint32_t verticesPerSegment{ 6 };

auto transformPoint(const math::Float4x4& transform, math::Float3 point) -> math::Float3
{
    return (transform * math::Float4{ point, 1.0f }).xyz();
}
}

// DebugLines -------------------------------------------------------------------------------------------

void DebugLines::line(math::Float3 from, math::Float3 to, math::Float4 color)
{
    m_segments.push_back({ .from = from, .to = to, .color = color });
}

void DebugLines::box(math::Float3 min, math::Float3 max, const math::Float4x4& transform, math::Float4 color)
{
    // Corner i takes max on the axes whose bit is set: bit 0 x, bit 1 y, bit 2 z
    std::array<math::Float3, 8> corners;
    for (std::uint32_t i = 0; i < corners.size(); ++i)
    {
        const math::Float3 local{ (i & 1) != 0 ? max.x : min.x, (i & 2) != 0 ? max.y : min.y, (i & 4) != 0 ? max.z : min.z };
        corners[i] = transformPoint(transform, local);
    }
    // Each edge joins two corners that differ on one axis
    for (std::uint32_t i = 0; i < corners.size(); ++i)
    {
        for (const std::uint32_t axis : { 1u, 2u, 4u })
        {
            if ((i & axis) == 0)
                line(corners[i], corners[i | axis], color);
        }
    }
}

void DebugLines::circle(math::Float3 center, math::Float3 u, math::Float3 v, const math::Float4x4& transform, math::Float4 color)
{
    const auto point = [&](std::uint32_t i) {
        const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i % debugCircleSegments) / static_cast<float>(debugCircleSegments);
        return transformPoint(transform, center + u * std::cos(angle) + v * std::sin(angle));
    };
    auto previous = point(0);
    for (std::uint32_t i = 1; i <= debugCircleSegments; ++i)
    {
        const auto next = point(i);
        line(previous, next, color);
        previous = next;
    }
}

void DebugLines::sphere(math::Float3 center, float radius, const math::Float4x4& transform, math::Float4 color)
{
    const math::Float3 x{ radius, 0.0f, 0.0f };
    const math::Float3 y{ 0.0f, radius, 0.0f };
    const math::Float3 z{ 0.0f, 0.0f, radius };
    circle(center, x, y, transform, color);
    circle(center, y, z, transform, color);
    circle(center, z, x, transform, color);
}

void DebugLines::cone(math::Float3 apex, math::Float3 axis, float length, float angle, math::Float4 color)
{
    assert(angle >= 0.0f && angle < std::numbers::pi_v<float> * 0.5f && "A cone is narrower than a half turn");
    const auto direction = math::normalize(axis);
    // Any vector off the axis gives the rim's plane
    const auto other = std::abs(direction.z) < 0.9f ? math::Float3{ 0.0f, 0.0f, 1.0f } : math::Float3{ 1.0f, 0.0f, 0.0f };
    const auto u = math::normalize(math::cross(direction, other));
    const auto v = math::cross(direction, u);
    const auto rimCenter = apex + direction * length;
    const float rimRadius = length * std::tan(angle);
    circle(rimCenter, u * rimRadius, v * rimRadius, math::Float4x4::identity(), color);
    for (const auto& side : { u, v, -u, -v })
        line(apex, rimCenter + side * rimRadius, color);
}

void DebugLines::frustum(const math::Float4x4& inverseViewProjection, math::Float4 color)
{
    // Corner i of the clip-space box: bit 0 x, bit 1 y, bit 2 the far plane
    std::array<math::Float3, 8> corners;
    for (std::uint32_t i = 0; i < corners.size(); ++i)
    {
        const math::Float4 clip{ (i & 1) != 0 ? 1.0f : -1.0f, (i & 2) != 0 ? 1.0f : -1.0f, (i & 4) != 0 ? math::farDepth : math::nearDepth, 1.0f };
        const auto world = inverseViewProjection * clip;
        corners[i] = world.xyz() / world.w;
    }
    for (std::uint32_t i = 0; i < corners.size(); ++i)
    {
        for (const std::uint32_t axis : { 1u, 2u, 4u })
        {
            if ((i & axis) == 0)
                line(corners[i], corners[i | axis], color);
        }
    }
}

void DebugLines::grid(math::Float3 center, float halfExtent, float spacing, math::Float4 color, std::uint32_t majorEvery, math::Float4 majorColor)
{
    if (spacing <= 0.0f || halfExtent < 0.0f)
        return;
    const auto lineColor = [&](std::int64_t index) {
        const auto every = static_cast<std::int64_t>(majorEvery);
        return every != 0 && index % every == 0 ? majorColor : color;
    };
    // The multiples of 'spacing' within the extent on X (lines along Y), then on Y (lines along X)
    const auto first = [&](float c) { return static_cast<std::int64_t>(std::ceil((c - halfExtent) / spacing)); };
    const auto last = [&](float c) { return static_cast<std::int64_t>(std::floor((c + halfExtent) / spacing)); };
    for (auto i = first(center.x); i <= last(center.x); ++i)
    {
        const float x = static_cast<float>(i) * spacing;
        line({ x, center.y - halfExtent, center.z }, { x, center.y + halfExtent, center.z }, lineColor(i));
    }
    for (auto i = first(center.y); i <= last(center.y); ++i)
    {
        const float y = static_cast<float>(i) * spacing;
        line({ center.x - halfExtent, y, center.z }, { center.x + halfExtent, y, center.z }, lineColor(i));
    }
}

// DebugLinePass ----------------------------------------------------------------------------------------

DebugLinePass::DebugLinePass(render_graph::ResourceDeclarations& declarations, const DebugLines& lines, const DefaultPassesDesc& desc,
    const ViewContext& view, const DebugLineNames& called) :
    m_name{ called.pass },
    m_lines{ lines },
    m_scene{ desc.scene },
    m_pipelines{ desc.pipelines },
    m_view{ view.index },
    m_targetEncodes{ desc.targetEncodes() },
    // Read and written: the lines blend over what the view's passes left.
    m_final{ declarations.addReference(names::finalImage, render_graph::access::colorAttachment) },
    // Fetched texel by texel in the fragment shader, which dims a line behind it
    m_depth{ declarations.addReference(names::depth, render_graph::access::sampledFragment) },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    m_segmentBuffer{ declarations.addBuffer(called.segments, render_graph::access::hostWrite,
        { .size = sizeof(DebugLines::Segment) * initialSegmentCapacity, .perFrame = true }) }
{
}

auto DebugLinePass::name() const -> std::string_view
{
    return m_name;
}

auto DebugLinePass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    const std::array attachments{ rhi::Pipeline::ColorAttachment{ .format = pool.format(m_final), .blend = rhi::BlendMode::Premultiplied } };
    auto pipeline = m_pipelines.graphics(pool.device(), "debug_lines.slang.spv",
        rhi::Pipeline::GraphicsDesc{
            .name = "DebugLines",
            .colorAttachments = attachments,
            .depth = { .test = false, .write = false }, // The fragment shader compares with "Depth" itself
            .cullMode = rhi::CullMode::None,
        });
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto DebugLinePass::prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    m_count = static_cast<std::uint32_t>(m_lines.segments().size());
    if (m_count == 0)
        return {};
    if (auto grown = pool.reserveBuffer(m_segmentBuffer, m_count, sizeof(DebugLines::Segment)); !grown)
        return std::unexpected{ std::move(grown.error()) };
    return {};
}

auto DebugLinePass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    // Without a camera the view's "CameraData" holds no camera of this frame
    if (m_count == 0 || !m_scene.current().camera(m_view))
        return;
    // Room was made for m_count segments; the lines are not meant to change between prepare and execute
    const auto segments = m_lines.segments().first(std::min<std::size_t>(m_count, m_lines.segments().size()));
    if (segments.empty())
        return;
    pool.write(m_segmentBuffer, std::as_bytes(segments));

    const auto extent = pool.extent(m_final);
    assert(pool.extent(m_depth).x == extent.x && pool.extent(m_depth).y == extent.y && "A view's \"Depth\" and \"Final\" share its extent");
    const auto& cmd = frameInfo.cmd;
    std::array colorAttachments{ rhi::Attachment::colorLoad(pool.texture(m_final).view) };
    cmd.beginRendering({ .colorAttachments = colorAttachments });
    cmd.bindPipeline(*m_pipeline);
    cmd.setViewport(extent);
    cmd.setScissor(extent);
    cmd.pushConstants(DebugLineConstants{
        .segments = pool.bufferAddress(m_segmentBuffer),
        .camera = pool.bufferAddress(m_cameraData),
        .depth = pool.sampledDescriptor(m_depth),
        .viewSize = { static_cast<float>(extent.x), static_cast<float>(extent.y) },
        .width = debugLineWidth,
        .hiddenAlpha = debugLineHiddenAlpha,
        .depthBias = debugLineDepthBias,
        .encodeSrgb = m_targetEncodes ? 0u : 1u,
    });
    cmd.draw(verticesPerSegment, static_cast<std::uint32_t>(segments.size()));
    cmd.endRendering();
}
}
