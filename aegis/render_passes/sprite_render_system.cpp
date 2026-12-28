module aegis.render_passes;
import std;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

namespace aegis::render_passes
{
SpriteRenderSystem::SpriteRenderSystem(std::uint32_t view) :
    m_view{ view }
{
}

auto SpriteRenderSystem::createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
    -> std::expected<void, render_graph::Error>
{
    std::vector<rhi::Pipeline::ColorAttachment> blended(targets.colorAttachments.begin(), targets.colorAttachments.end());
    for (auto& attachment : blended)
        attachment.blend = rhi::BlendMode::Premultiplied;

    auto pipeline = pipelines.graphics(device, "sprite.slang.spv",
        rhi::Pipeline::GraphicsDesc{
            .name = "Sprites",
            .colorAttachments = blended,
            .depthAttachment = targets.depthAttachment,
            .depth = { .test = true, .write = false, .compareOp = nearerDepth },
            .cullMode = rhi::CullMode::None,
        });
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;

    auto sampler = pipelines.sampler(device, { .name = "SpriteSampler", .addressMode = rhi::SamplerAddressMode::ClampToEdge });
    if (!sampler)
        return std::unexpected{ sampler.error() };
    m_sampler = *sampler;
    return {};
}

auto SpriteRenderSystem::prepare(const FrameScene& frameScene) -> std::expected<void, render_graph::Error>
{
    m_sprites.clear();
    if (const auto camera = frameScene.camera(m_view))
        m_sprites = detail::visibleSprites(frameScene.sprites, *camera);
    // A texture file's own sampler repeats, which would filter the opposite edge into the quad's border
    for (auto& sprite : m_sprites)
        sprite.texture.sampler = m_sampler;
    return {};
}

auto SpriteRenderSystem::render(const RenderContext& context) -> void
{
    if (m_sprites.empty() || !context.viewCamera || context.sprites == 0)
        return;

    context.cmd.bindPipeline(*m_pipeline);
    context.cmd.pushConstants(SpriteConstants{
        .sprites = context.sprites,
        .camera = context.camera,
        .lighting = context.lighting,
    });
    context.cmd.draw(6, static_cast<std::uint32_t>(m_sprites.size()));
}
}

namespace aegis::render_passes::detail
{
auto spriteCorners(const FrameScene::Sprite& sprite, const FrameScene::Camera& camera) -> std::array<math::Float3, 4>
{
    constexpr float endOnEpsilon{ 1e-6f }; // sprite.slang's END_ON_EPSILON

    math::Float3 right{ camera.view.row(0) };
    math::Float3 up{ camera.view.row(1) };
    if (sprite.axis != math::Float3{ 0.0f })
    {
        const auto toCamera = camera.position - sprite.position;
        const auto side = math::cross(sprite.axis, toCamera);
        const float sideLength = math::length(side);
        up = sprite.axis;
        right = sideLength > endOnEpsilon * math::length(toCamera) ? side / sideLength : math::Float3{ 0.0f };
    }

    const auto toRight = right * (sprite.size.x * 0.5f);
    const auto toTop = up * (sprite.size.y * 0.5f);
    return {
        sprite.position - toRight - toTop,
        sprite.position + toRight - toTop,
        sprite.position - toRight + toTop,
        sprite.position + toRight + toTop,
    };
}

auto visibleSprites(std::span<const FrameScene::Sprite> sprites, const FrameScene::Camera& camera) -> std::vector<SpriteData>
{
    const auto frustum = render_graph::Frustum::extractFrom(camera.projection * camera.view);
    std::vector<DepthSortedDraw> order;
    for (std::uint32_t i = 0; i < sprites.size(); ++i)
    {
        const auto& sprite = sprites[i];
        // Written so that a NaN is left out too
        if (!(sprite.size.x > 0.0f && sprite.size.y > 0.0f && sprite.color.w > 0.0f))
            continue;
        // The sphere around the quad, whichever way it turns
        if (!frustum.intersects(sprite.position, math::length(sprite.size) * 0.5f))
            continue;
        order.push_back({ .depth = viewDepth(camera.view, sprite.position), .index = i });
    }
    sortBackToFront(order);

    std::vector<SpriteData> visible;
    visible.reserve(order.size());
    for (const auto& draw : order)
    {
        const auto& sprite = sprites[draw.index];
        visible.push_back({
            .position = sprite.position,
            .axis = sprite.axis,
            .size = sprite.size,
            .color = math::Float4{ sprite.color.xyz(), std::min(sprite.color.w, 1.0f) },
            .uvRect = sprite.uvRect,
            .texture = sprite.texture.value_or(rhi::TextureDescriptor{}),
            .textured = sprite.texture ? 1u : 0u,
            .blend = sprite.blend,
        });
    }
    return visible;
}
}
