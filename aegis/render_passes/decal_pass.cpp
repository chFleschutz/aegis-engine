module aegis.render_passes;
import std;
import aegis.assets;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
namespace
{
// A decal's box: two triangles per face (decal.slang)
constexpr std::uint32_t verticesPerBox{ 36 };
// Half the diagonal of the box, 1 on each side
constexpr float boxRadius{ std::numbers::sqrt3_v<float> * 0.5f };
}

DecalPass::DecalPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines, std::uint32_t view) :
    m_scene{ scene },
    m_pipelineLibrary{ pipelines },
    m_view{ view },
    // Read and written: the decals blend over what the geometry passes left.
    m_targets{
        declarations.addReference(names::normal, render_graph::access::colorAttachment),
        declarations.addReference(names::albedo, render_graph::access::colorAttachment),
        declarations.addReference(names::arm, render_graph::access::colorAttachment),
    },
    // Fetched texel by texel: the surface behind each fragment of the box
    m_depth{ declarations.addReference(names::depth, render_graph::access::sampledFragment) },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    m_pipelines{ [this](const PipelineKey& key) { return findPipeline(key); } }
{
}

auto DecalPass::name() const -> std::string_view
{
    return "Decals";
}

auto DecalPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    m_device = &pool.device();
    m_colorAttachments.clear();
    for (const auto target : m_targets)
        m_colorAttachments.push_back({ .format = pool.format(target) });
    return {};
}

auto DecalPass::prepare(render_graph::ResourcePool& /*pool*/) -> std::expected<void, render_graph::Error>
{
    for (const auto& decal : m_scene.current().decals)
    {
        if (auto prepared = m_pipelines.prepare(detail::decalPipelineKey(decal)); !prepared)
            return std::unexpected{ std::move(prepared.error()) };
    }
    return {};
}

auto DecalPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    m_drawn = 0;
    const auto& scene = m_scene.current();
    const auto camera = scene.camera(m_view);
    if (!camera)
        return;

    // The decals to draw, each with its pipeline: one still in creation waits.
    std::vector<std::pair<const FrameScene::Decal*, const rhi::Pipeline*>> draws;
    for (const auto index : detail::visibleDecals(scene.decals, *camera))
    {
        const auto& decal = scene.decals[index];
        if (const auto* pipeline = m_pipelines.find(detail::decalPipelineKey(decal)))
            draws.emplace_back(&decal, *pipeline);
    }
    if (draws.empty())
        return;

    std::array<rhi::Attachment, 3> colorAttachments{
        rhi::Attachment::colorLoad(pool.texture(m_targets[0]).view),
        rhi::Attachment::colorLoad(pool.texture(m_targets[1]).view),
        rhi::Attachment::colorLoad(pool.texture(m_targets[2]).view),
    };
    const auto extent = pool.extent(m_targets[0]);
    const auto& cmd = frameInfo.cmd;
    cmd.beginRendering({ .colorAttachments = colorAttachments });
    cmd.setViewport(extent);
    cmd.setScissor(extent);
    const rhi::Pipeline* bound{ nullptr };
    for (const auto& [decal, pipeline] : draws)
    {
        if (pipeline != bound)
        {
            cmd.bindPipeline(*pipeline);
            bound = pipeline;
        }
        cmd.pushConstants(DecalConstants{
            .model = detail::toModelRows(decal->model),
            .inverseModel = detail::toModelRows(decal->inverseModel),
            .camera = pool.bufferAddress(m_cameraData),
            .material = scene.instances.parameterAddress(*decal->material, frameInfo.frameIndex),
            .depth = pool.sampledDescriptor(m_depth),
            .opacity = std::min(decal->opacity, 1.0f),
            .fadeCosine = detail::decalFadeCosine(decal->angleFade),
        });
        cmd.draw(verticesPerBox);
    }
    cmd.endRendering();
    m_drawn = static_cast<std::uint32_t>(draws.size());
}

auto DecalPass::findPipeline(const PipelineKey& key) const -> std::expected<std::optional<const rhi::Pipeline*>, render_graph::Error>
{
    const auto state = pipelineState(key);
    auto attachments = m_colorAttachments;
    for (auto& attachment : attachments)
    {
        attachment.blend = state.blend;
        attachment.writeAlpha = state.writeAlpha;
    }

    const auto shader = techniqueShader(shaderFile, key.variant);
    std::vector stages{ ShaderEntry{ rhi::ShaderStage::Vertex, shader, "vertexMain" } };
    if (const auto fragment = fragmentEntry(key.technique, key.variant))
        stages.push_back(ShaderEntry{ rhi::ShaderStage::Fragment, shader, *fragment });

    // On a job: the decals of a new template draw from the frame its pipeline is done.
    return cacheEntry(m_pipelineLibrary.startGraphics(*m_device,
        rhi::Pipeline::GraphicsDesc{
            .name = key.frontFace == rhi::FrontFace::Clockwise ? "DecalsMirrored" : "Decals",
            .colorAttachments = attachments,
            // The fragment shader finds the surface in "Depth" itself
            .depth = { .test = false, .write = state.depthWrite },
            .cullMode = state.cullMode,
            .frontFace = state.frontFace,
        },
        stages));
}
}

namespace aegis::render_passes::detail
{
auto decalUv(const math::Float4x4& inverseModel, math::Float3 world) -> std::optional<math::Float2>
{
    const auto local = (inverseModel * math::Float4{ world, 1.0f }).xyz();
    const auto distance = math::abs(local);
    if (std::max({ distance.x, distance.y, distance.z }) > 0.5f)
        return std::nullopt;
    return math::Float2{ local.x + 0.5f, 0.5f - local.z };
}

auto decalFadeCosine(float angleFade) -> float
{
    return std::cos(std::clamp(angleFade, math::radians(1.0f), math::radians(180.0f)));
}

auto decalFadeWeight(math::Float3 normal, math::Float3 projection, float fadeCosine) -> float
{
    return std::clamp((-math::dot(normal, projection) - fadeCosine) / (1.0f - fadeCosine), 0.0f, 1.0f);
}

auto decalPipelineKey(const FrameScene::Decal& decal) -> PipelineKey
{
    // A mirrored box winds its faces the other way.
    const bool mirrored = math::determinant(math::Float3x3{ decal.model }) < 0.0f;
    return {
        .technique = Technique::Decal,
        .variant = { .materialTemplate = decal.material->materialTemplate() },
        .frontFace = mirrored ? rhi::FrontFace::Clockwise : rhi::FrontFace::CounterClockwise,
    };
}

auto visibleDecals(std::span<const FrameScene::Decal> decals, const FrameScene::Camera& camera) -> std::vector<std::uint32_t>
{
    const auto frustum = render_graph::Frustum::extractFrom(camera.projection * camera.view);
    std::vector<std::uint32_t> visible;
    for (std::uint32_t i = 0; i < decals.size(); ++i)
    {
        const auto bounds = worldBoundingSphere(decals[i].model, { .center = {}, .radius = boxRadius });
        if (decals[i].opacity > 0.0f && frustum.intersects(bounds.center, bounds.radius))
            visible.push_back(i);
    }
    return visible;
}
}
