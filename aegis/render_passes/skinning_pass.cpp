module aegis.render_passes;
import std;
import aegis.assets;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
SkinningPass::SkinningPass(render_graph::ResourceDeclarations& /*declarations*/, const FrameSceneSource& scene, PipelineLibrary& pipelines) :
    m_scene{ scene },
    m_pipelines{ pipelines }
{
}

auto SkinningPass::name() const -> std::string_view
{
    return "Skinning";
}

auto SkinningPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto pipeline = m_pipelines.compute(pool.device(), "Skinning", std::format("{}.slang.spv", shaderFile));
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto SkinningPass::execute(render_graph::ResourcePool& /*pool*/, const render_graph::FrameInfo& frameInfo) -> void
{
    m_skinned = 0;
    m_history.beginFrame();
    const auto& scene = m_scene.current();
    const auto& store = scene.instances;
    const auto frusta = detail::viewFrusta(scene.views);
    if (frusta.empty())
        return;

    const auto& cmd = frameInfo.cmd;
    const auto skin = [&](std::span<const InstanceId> ids, std::span<const assets::BoundingSphere> bounds) {
        for (std::size_t position = 0; position < ids.size(); ++position)
        {
            const auto target = store.skinning(ids[position], frameInfo.frameIndex);
            if (!target || !detail::insideAnyFrustum(detail::skinningBounds(bounds[position]), frusta))
                continue;
            if (m_skinned++ == 0)
            {
                // The output half this frame writes was last read two frames ago, by any shader stage of either path.
                cmd.memoryBarrier(rhi::ResourceState::shaderRead(rhi::ShaderStage::All), computeStorage);
                cmd.bindPipeline(*m_pipeline);
            }
            // Without last frame's pose in the other buffer, this frame's goes there too: no motion from the pose.
            const bool previousValid = !target->created && m_history.wroteLastFrame(target->previousVertices);
            m_history.record(target->vertices);
            cmd.pushConstants(SkinningConstants{
                .sourceVertices = target->sourceVertices,
                .skinWeights = target->skinWeights,
                .palette = target->palette,
                .vertices = target->vertices,
                .previousVertices = previousValid ? 0 : target->previousVertices,
                .vertexCount = target->vertexCount,
                .jointCount = target->jointCount,
            });
            cmd.dispatch(groupCount(target->vertexCount, skinningGroupSize));
        }
    };
    skin(store.staticIds(), store.staticBounds());
    skin(store.dynamicIds(), store.dynamicBounds());

    // Culling reads the mesh blocks, the geometry passes the vertices: every later stage of the frame.
    if (m_skinned > 0)
        cmd.memoryBarrier(computeStorage, rhi::ResourceState::shaderRead(rhi::ShaderStage::All));
}

namespace detail
{
auto SkinOutputHistory::beginFrame() -> void
{
    std::swap(m_last, m_current);
    m_current.clear();
    std::ranges::sort(m_last);
}

auto SkinOutputHistory::record(rhi::DeviceAddress vertices) -> void
{
    m_current.push_back(vertices);
}

auto SkinOutputHistory::wroteLastFrame(rhi::DeviceAddress vertices) const -> bool
{
    return std::ranges::binary_search(m_last, vertices);
}

auto skinVertex(const assets::Vertex& vertex, const assets::SkinWeights& weights, std::span<const math::Float3x4> palette) -> assets::Vertex
{
    auto skin = math::Float3x4::zero();
    for (std::size_t slot = 0; slot < weights.joints.size(); ++slot)
    {
        if (weights.joints[slot] >= palette.size())
            continue; // A joint the palette lacks moves nothing, as in the shader
        const float weight = static_cast<float>(weights.weights[slot]) / 65535.0f;
        const auto& joint = palette[weights.joints[slot]];
        for (std::uint32_t row = 0; row < 3; ++row)
        {
            for (std::uint32_t column = 0; column < 4; ++column)
                skin[row, column] += weight * joint[row, column];
        }
    }

    const auto transformDirection = [&](const math::Float3& direction) {
        const math::Float3 moved{ math::dot(math::Float3{ skin.row(0) }, direction), math::dot(math::Float3{ skin.row(1) }, direction),
            math::dot(math::Float3{ skin.row(2) }, direction) };
        const float length = math::length(moved);
        return length > 0.0f ? moved / length : moved;
    };
    const math::Float4 position{ vertex.position, 1.0f };
    auto skinned = vertex;
    skinned.position = { math::dot(skin.row(0), position), math::dot(skin.row(1), position), math::dot(skin.row(2), position) };
    skinned.normal = transformDirection(vertex.normal);
    const bool mirrors = math::determinant(math::Float3x3{ skin }) < 0.0f; // Negates the bitangent sign, as in the shader
    skinned.tangent = math::Float4{ transformDirection(math::Float3{ vertex.tangent }), mirrors ? -vertex.tangent.w : vertex.tangent.w };
    return skinned;
}

auto skinningBounds(const assets::BoundingSphere& bounds) -> assets::BoundingSphere
{
    // The GPU transforms the bounds again for culling, in other float steps: a margin keeps an instance it may draw
    // skinned.
    return { .center = bounds.center, .radius = bounds.radius * 1.01f + 0.01f };
}

auto viewFrusta(std::span<const FrameScene::View> views) -> std::vector<render_graph::Frustum>
{
    std::vector<render_graph::Frustum> frusta;
    for (const auto& view : views)
    {
        if (view.camera)
            frusta.push_back(render_graph::Frustum::extractFrom(view.camera->projection * view.camera->view));
    }
    return frusta;
}

auto insideAnyFrustum(const assets::BoundingSphere& bounds, std::span<const render_graph::Frustum> frusta) -> bool
{
    return std::ranges::any_of(frusta, [&](const auto& frustum) { return frustum.intersects(bounds.center, bounds.radius); });
}
}
}
