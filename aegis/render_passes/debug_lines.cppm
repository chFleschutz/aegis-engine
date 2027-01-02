export module aegis.render_passes:debug_lines;
import std;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes.scene;
import aegis.rhi;
import :default_graph;
import :pipeline_library;

export namespace aegis::render_passes
{
/// @brief The segments DebugLines::sphere and cone draw each circle with.
inline constexpr std::uint32_t debugCircleSegments{ 32 };
/// @brief How wide DebugLinePass draws a line, in pixels.
inline constexpr float debugLineWidth{ 1.5f };
/// @brief The share of its alpha a line keeps where the view's geometry hides it (behind "Depth").
inline constexpr float debugLineHiddenAlpha{ 0.25f };
/// @brief How far behind the view's depth a line still counts as shown, as a fraction of its view depth: "Depth" is
///        drawn jittered and the lines are not, so a line lying on a surface differs from it by up to a pixel's worth.
inline constexpr float debugLineDepthBias{ 0.01f };

/// @brief World-space line segments for DebugLinePass to draw, with helpers that append shapes as segments. Whoever
///        builds the graph owns it and refills it as the shapes change; the pass reads it while it prepares each frame.
class DebugLines
{
public:
    /// @brief debug_lines.slang's Segment: one line from 'from' to 'to' in world space, in a linear color with
    ///        straight alpha.
    struct Segment
    {
        math::Float3 from;
        math::Float3 to;
        math::Float4 color;
    };

    /// @brief Appends one segment.
    void line(math::Float3 from, math::Float3 to, math::Float4 color);
    /// @brief Appends the 12 edges of the box from 'min' to 'max', moved into the world by 'transform'.
    void box(math::Float3 min, math::Float3 max, const math::Float4x4& transform, math::Float4 color);
    /// @brief Appends a sphere as three great circles of debugCircleSegments segments each, around 'center' in the
    ///        planes of the transform's axes (XY, YZ, ZX), moved into the world by 'transform'.
    void sphere(math::Float3 center, float radius, const math::Float4x4& transform, math::Float4 color);
    /// @brief Appends a cone from 'apex' along 'axis' (any length but zero) for 'length', 'angle' radians wide from
    ///        the axis to its side: its rim circle (debugCircleSegments segments) and four edges from the apex to the
    ///        rim, a quarter turn apart. 'angle' is below a quarter turn.
    void cone(math::Float3 apex, math::Float3 axis, float length, float angle, math::Float4 color);
    /// @brief Appends the 12 edges of the clip-space box (x and y from -1 to 1, depth from near to far) unprojected through
    ///        'inverseViewProjection': a camera's frustum from its near to its far plane.
    void frustum(const math::Float4x4& inverseViewProjection, math::Float4 color);
    /// @brief Appends a grid in the horizontal plane through 'center' (Z = center.z; the editor's floor is Z = 0): lines
    ///        along X and along Y at the multiples of 'spacing' within 'halfExtent' of the center, so the lines stay put
    ///        while the center moves. Every 'majorEvery'-th line (counted from the world's origin) is 'majorColor'
    ///        instead; 0 draws none so. It appends about 4 * halfExtent / spacing segments: keep the two in proportion.
    void grid(math::Float3 center, float halfExtent, float spacing, math::Float4 color, std::uint32_t majorEvery = 0,
        math::Float4 majorColor = {});
    /// @brief Removes every segment.
    void clear() { m_segments.clear(); }

    [[nodiscard]] auto segments() const -> std::span<const Segment> { return m_segments; }

private:
    // A circle of debugCircleSegments segments around 'center' in the plane of 'u' and 'v' (each a radius long)
    void circle(math::Float3 center, math::Float3 u, math::Float3 v, const math::Float4x4& transform, math::Float4 color);

    std::vector<Segment> m_segments;
};

/// @brief What a DebugLinePass and the buffer it creates are called in the frame graph (in a scope, after its name): each
///        pass of one view needs names of its own. The defaults are the editor's.
struct DebugLineNames
{
    std::string_view pass{ "Debug Lines" };
    std::string_view segments{ "DebugLineSegments" };
};

/// @brief Draws a DebugLines' segments onto a main view's "Final", after its scene passes: each a screen-facing quad
///        debugLineWidth pixels wide, through the view's unjittered camera ("CameraData"), alpha blended. Where the
///        view's "Depth" hides a line, it draws at debugLineHiddenAlpha of its alpha. Add it in the view's scope (a
///        shell's buildGraph or a game's graph hook); with several views, one per view, which may share the lines. It
///        records nothing while the lines are empty or the view has no camera.
class DebugLinePass : public render_graph::RenderPass
{
public:
    /// @brief 'lines' must outlive the pass; 'desc' and 'view' are those the pass is declared with, whose scene and
    ///        pipelines outlive the graph.
    DebugLinePass(render_graph::ResourceDeclarations& declarations, const DebugLines& lines, const DefaultPassesDesc& desc,
        const ViewContext& view, const DebugLineNames& called = {});

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    std::string m_name;
    const DebugLines& m_lines;
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    bool m_targetEncodes;
    render_graph::ResourceId m_final;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_cameraData;
    render_graph::ResourceId m_segmentBuffer; // DebugLineNames::segments, the frame's DebugLines::Segment entries
    const rhi::Pipeline* m_pipeline{ nullptr };
    std::uint32_t m_count{ 0 }; // The segments prepare made room for
};
}
