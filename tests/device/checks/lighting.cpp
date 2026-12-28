module aegis.test;

import std;
import aegis.asset_library;
import aegis.asset_library.gpu;
import aegis.assets;
import aegis.math;
import aegis.paths;
import aegis.render_graph;
import aegis.render_passes;
import aegis.renderer;
import aegis.rhi;

namespace aegis::test
{
namespace
{
// Copies "SceneColor" into a host-readable buffer at the end of the frame.
class SceneColorReadbackPass : public render_graph::RenderPass
{
public:
    SceneColorReadbackPass(render_graph::ResourceDeclarations& declarations, rhi::BufferHandle readback) :
        m_sceneColor{ declarations.addReference(render_passes::names::sceneColor, render_graph::access::transferSrc) },
        m_readback{ readback }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "Scene Color Readback"; }

    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override
    {
        const auto extent = pool.extent(m_sceneColor);
        const std::array regions{ rhi::BufferImageCopy{ .extent = { extent.x, extent.y, 1 } } };
        frameInfo.cmd.copyImageToBuffer(pool.texture(m_sceneColor).image, pool.device().get(m_readback), regions);
    }

private:
    render_graph::ResourceId m_sceneColor;
    rhi::BufferHandle m_readback;
};
}

// The highlight of a point light at the camera, on the engine cube's front face in ever smoother metal: every pixel's
// light and view directions coincide there, and the middle one looks straight at the highlight's peak. The peak never
// falls as the surface gets smoother, and a light too bright for "SceneColor" gives its largest value; no pixel is
// infinite or NaN. The lighting pass shades alike on both geometry paths, so one covers it.
auto Harness::verifyHighlights() -> std::expected<void, std::string>
{
    constexpr auto framesInFlight = renderer::Renderer::maxFramesInFlight;
    constexpr rhi::Extent2D extent{ 129, 129 }; // Odd: the middle pixel's center is on the camera's axis
    constexpr float maxHalfFloat{ 65504.0f };
    constexpr math::Float3 position{ 0.0f, -1.5f, 0.0f }; // 1 m from the cube's front face, which fills most of the view

    const auto content = assets::ProjectStore::open({ .scan = { .roots = { { paths::content(), true } } } });
    if (!content)
        return std::unexpected{ std::format("Engine content: {}", assets::describe(content.error())) };
    auto templates = loadEngineTemplates(**content, paths::shaders());
    if (!templates)
        return std::unexpected{ std::format("Material templates: {}", describe(templates.error())) };
    auto defaults = assets::DefaultAssets::create(*m_device, *templates);
    if (!defaults)
        return std::unexpected{ std::format("Default assets: {}", assets::describe(defaults.error())) };
    auto cube = loadModel({ .device = *m_device, .defaults = *defaults }, paths::content() / "cube.obj");
    if (!cube)
        return std::unexpected{ std::format("Loading the engine cube: {}", assets::describe(cube.error())) };
    if (auto flushed = flushAndWait(); !flushed)
        return flushed;
    const auto mesh = cube->meshes.at(0).primitives.at(0).mesh.shared();

    auto readback = m_device->createBuffer({
        .name = "SceneColorReadback",
        .size = std::size_t{ extent.x } * extent.y * 8, // RGBA16_SFLOAT
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "Failed to create the scene color readback buffer" };

    std::expected<void, std::string> result;
    {
        render_passes::InstanceStore store;
        render_passes::FrameSceneSource source;
        render_passes::PipelineLibrary pipelines;
        render_passes::LightingPass::Settings settings;
        render_graph::GraphBuilder builder;
        builder.add<render_passes::SceneUpdatePass>(source, 0u);
        builder.add<render_passes::LightUpdatePass>(source);
        builder.add<render_passes::GeometryPass>(source, pipelines).addRenderSystem<render_passes::StaticMeshRenderSystem>();
        builder.add<render_passes::LightCullingPass>(source, pipelines, settings);
        builder.add<render_passes::LightingPass>(source, pipelines, settings);
        builder.add<SceneColorReadbackPass>(*readback);
        auto created = render_graph::FrameGraph::create(*m_device, std::move(builder), extent, framesInFlight);
        if (!created)
        {
            m_device->free(*readback);
            return std::unexpected{ std::format("Compiling the highlight graph: {}", describe(created.error())) };
        }
        auto& graph = **created;

        std::uint32_t frame{ 0 };
        // The red channel of the middle pixel of the cube in metal of 'roughness', lit from the camera; an error if any
        // channel of any pixel isn't finite.
        const auto render = [&](float roughness, float intensity) -> std::expected<float, std::string> {
            auto material = assets::Material::create(defaults->pbrTemplate);
            for (const auto& [name, value] : { std::pair{ "metallic", 1.0f }, std::pair{ "roughness", roughness } })
            {
                if (auto set = material->setParameter(name, value); !set)
                    return std::unexpected{ std::format("Setting '{}': {}", name, assets::describe(set.error())) };
            }
            const auto added = store.add({ .model = render_passes::detail::toModelRows(math::Float4x4::identity()), .mesh = mesh, .material = material },
                material->variant(), false);
            if (!added)
                return std::unexpected{ std::format("Adding the cube: {}", render_graph::describe(added.error())) };
            const render_passes::FrameScene::Camera camera{
                .view = math::viewMatrix(position, math::world::forward<float>),
                .projection = math::perspective(math::radians(60.0f), 1.0f, 0.1f, 100.0f),
                .position = position,
                .cut = true,
            };
            const render_passes::FrameScene scene{
                .instances = store,
                .views = { { .name = "Main", .camera = camera } },
                .pointLights = { { .position = position, .intensity = intensity } },
            };
            const auto bound = source.bind(scene);
            if (auto prepared = graph.prepare(); !prepared)
                return std::unexpected{ std::format("Preparing frame {}: {}", frame, describe(prepared.error())) };
            if (auto updated = store.updateMaterials(*m_device, frame % framesInFlight, framesInFlight); !updated)
                return std::unexpected{ std::format("Updating the materials: {}", describe(updated.error())) };
            auto ran = submitAndWait("HighlightFrame", [&](const auto& cmd) { graph.execute(cmd, frame % framesInFlight, {}); });
            if (!ran)
                return std::unexpected{ ran.error() };
            store.endFrame();
            ++frame;
            store.remove(*added);

            std::vector<std::uint16_t> halves(std::size_t{ extent.x } * extent.y * 4);
            m_device->get(*readback).read(reinterpret_cast<std::byte*>(halves.data()), halves.size() * 2);
            for (std::size_t i = 0; i < halves.size(); ++i)
            {
                if (const auto value = halfToFloat(halves[i]); !std::isfinite(value))
                {
                    return std::unexpected{ std::format("Roughness {}, intensity {}: channel {} of pixel ({}, {}) is {}", roughness, intensity,
                        i % 4, i / 4 % extent.x, i / 4 / extent.x, value) };
                }
            }
            return halfToFloat(halves[(std::size_t{ extent.y / 2 } * extent.x + extent.x / 2) * 4]);
        };

        result = [&]() -> std::expected<void, std::string> {
            float rougher{ 0.0f };
            for (const float roughness : { 1.0f, 0.5f, 0.2f, 0.1f, 0.05f, 0.0f })
            {
                const auto peak = render(roughness, 1.0f);
                if (!peak)
                    return std::unexpected{ peak.error() };
                // Below the roughness direct light is clamped to, the peak stays: only the half float's rounding differs.
                if (!(*peak > 0.0f) || *peak < rougher * 0.999f)
                    return std::unexpected{ std::format("Roughness {}: the highlight's peak is {}, a rougher surface's {}", roughness, *peak, rougher) };
                rougher = *peak;
            }

            // So bright that the smooth surfaces' highlight overflows a float too: a driver may store a finite color above
            // the largest half float as that value, which would hide a missing clamp.
            constexpr float tooBright{ 1.0e36f };
            for (const float roughness : { 0.0f, 0.1f, 1.0f })
            {
                const auto peak = render(roughness, tooBright);
                if (!peak)
                    return std::unexpected{ peak.error() };
                if (*peak != maxHalfFloat)
                    return std::unexpected{ std::format("Roughness {}: a light too bright for the scene color gives {}, want {}", roughness, *peak, maxHalfFloat) };
            }
            return {};
        }();
        m_device->waitIdle();
    }
    m_device->free(*readback);
    if (!result)
        return std::unexpected{ std::format("Highlights: {}", result.error()) };

    std::println("Highlights verified: a light at the camera, brighter the smoother the surface, and finite however bright");
    return {};
}
}
