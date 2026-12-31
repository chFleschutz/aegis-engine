module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.render_bridge;
import aegis.render_passes;
import aegis.rhi;
import aegis.world;

namespace aegis::test
{
namespace
{
class MutationCheck final : public SceneCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        m_helmet = findByName(world.registry(), "DamagedHelmet");
        if (!m_helmet)
            return std::unexpected{ std::format("{} has no entity named DamagedHelmet", run().scene) };
        return {};
    }

    // Changes the scene the way an editor or gameplay code would, while frames are in flight, and checks that the
    // GPU-driven path follows.
    // Frame 30 loads a second model, 60 destroys the first one, 90 edits the second one's materials and
    // 120 sets them to cull nothing, adding a dynamic copy of one of its parts in the same frame. The frame
    // after each of the first two, the instance pass must have written as many static instances as the scene
    // holds; after the third, every instance of those materials, static and dynamic, must be in their new
    // variant's batch, with a pipeline for it. 130 moves the copy and makes it static in one go, and 140 makes
    // it dynamic again and moves it back: the frame after each, its instance must be in the set it joined, where
    // its Transform puts it. The last frame (--screenshot) shows the second model, in red, and the copy at the
    // model's origin.
    auto afterUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        constexpr std::uint32_t loadFrame{ 30 };
        constexpr std::uint32_t destroyFrame{ 60 };
        constexpr std::uint32_t editFrame{ 90 };
        constexpr std::uint32_t cullFrame{ 120 };
        constexpr std::uint32_t staticFrame{ 130 };
        constexpr std::uint32_t dynamicFrame{ 140 };
        auto& registry = context.world.registry();

        // The frame after a change: the instances written for it match the scene.
        const auto verifyWritten = [&](std::string_view what, bool grew) -> std::expected<void, std::string> {
            const auto expected = drawableStatic(registry);
            if (grew ? expected <= m_staticDrawn : expected >= m_staticDrawn)
                return std::unexpected{ std::format("{} did not change the scene's static instances ({} before, {} after)", what, m_staticDrawn, expected) };
            if (const auto written = writtenStatic(context.frameGraph); written && *written != expected)
                return std::unexpected{ std::format("after {}: {} static instances written, the scene has {}", what, *written, expected) };
            std::println("Scene change verified: {} -> {} static instances after {}", m_staticDrawn, expected, what);
            m_staticDrawn = expected;
            return {};
        };

        if (frame == loadFrame)
        {
            m_staticDrawn = drawableStatic(registry);
            auto model = instantiateModel(context.assets, context.world, "models/sci_fi_helmet/SciFiHelmet.gltf");
            if (!model)
                return std::unexpected{ std::format("Loading the second model: {}", model.error()) };
            m_addedModel = *model;
            registry.get<Transform>(m_addedModel).location = math::Float3{ 0.9f, 0.0f, 0.0f };
            registry.markStaticDirty(m_addedModel);
        }
        else if (frame == loadFrame + 1)
        {
            return verifyWritten("loading a model", true);
        }
        else if (frame == destroyFrame)
        {
            registry.destroy(m_helmet);
        }
        else if (frame == destroyFrame + 1)
        {
            return verifyWritten("destroying a model", false);
        }
        else if (frame == editFrame)
        {
            std::uint32_t edited{ 0 };
            for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
            {
                if (renderer.material && renderer.material->setParameter("albedo", math::Float3{ 1.0f, 0.1f, 0.1f }))
                    ++edited;
            }
            if (edited == 0)
                return std::unexpected{ "no material to edit" };
        }
        else if (frame == cullFrame)
        {
            m_culled.clear();
            std::optional<MeshRenderer> part;
            for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
            {
                if (!renderer.mesh || !renderer.material || std::ranges::contains(m_culled, renderer.material.shared()))
                    continue;
                renderer.material->setCullMode(rhi::CullMode::None);
                m_culled.push_back(renderer.material.shared());
                part = renderer;
            }
            if (!part)
                return std::unexpected{ "no material to set to cull nothing" };
            // A new instance of a material whose variant changed is added in the new batch at once; the static
            // instances of that material must follow it there.
            m_copy = registry.create("Culled Copy", math::Float3{ 0.9f, 0.0f, 0.0f });
            registry.add<MeshRenderer>(m_copy, *part);
            registry.add<DynamicTag>(m_copy);
        }
        else if (frame == cullFrame + 1)
        {
            return verifyCulled(context);
        }
        else if (frame == staticFrame)
        {
            // Moved in the frame it turns static: it must still show up where it went, not where it was.
            registry.get<Transform>(m_copy).location = math::Float3{ 0.9f, 0.5f, 0.0f };
            registry.remove<DynamicTag>(m_copy);
        }
        else if (frame == dynamicFrame)
        {
            registry.add<DynamicTag>(m_copy);
            registry.get<Transform>(m_copy).location = math::Float3{ 0.9f, 0.0f, 0.0f };
        }
        else if (frame == staticFrame + 1 || frame == dynamicFrame + 1)
        {
            return verifyCopyDrawn(context, frame == dynamicFrame + 1);
        }
        return {};
    }

    void onShutdown() override { m_culled.clear(); }

private:
    // The frame after the copy's DynamicTag came or went: its instance is in the set it joined, drawn where its
    // Transform puts it.
    auto verifyCopyDrawn(FrameContext& context, bool dynamic) -> std::expected<void, std::string>
    {
        const auto& registry = context.world.registry();
        const auto* name = dynamic ? "dynamic" : "static";
        if (!registry.valid(m_copy) || !registry.has<RenderInstance>(m_copy))
            return std::unexpected{ std::format("the copy made {} has no render instance", name) };
        const auto& id = registry.get<RenderInstance>(m_copy).id;
        const auto& instances = context.instances(context.world);
        if (!id || !instances.contains(*id))
            return std::unexpected{ std::format("the copy made {} is not drawn", name) };
        if (instances.isDynamic(*id) != dynamic)
            return std::unexpected{ std::format("the copy made {} is drawn as {}", name, instances.isDynamic(*id) ? "dynamic" : "static") };
        const auto expected = render_passes::detail::toModelRows(registry.get<Transform>(m_copy).matrix());
        if (!render_passes::detail::sameModel(instances.get(*id).model, expected))
        {
            const auto& model = instances.get(*id).model;
            return std::unexpected{ std::format("the copy made {} is drawn at ({}, {}, {}), its Transform puts it at ({}, {}, {})", name,
                model[0, 3], model[1, 3], model[2, 3], expected[0, 3], expected[1, 3], expected[2, 3]) };
        }
        std::println("DynamicTag change verified: the copy made {} is drawn as {}, where its Transform puts it", name, name);
        return {};
    }

    // The frame after the materials were set to cull nothing: every instance of each is in the batch of its new
    // variant, and the geometry pass created that variant's pipeline.
    auto verifyCulled(const FrameContext& context) const -> std::expected<void, std::string>
    {
        std::array<std::uint32_t, 2> moved{}; // Static, dynamic
        const auto& instances = context.instances(context.world);
        for (const auto& material : m_culled)
        {
            const auto variant = material->variant();
            const auto batch = instances.batchId(variant);
            if (!batch)
                return std::unexpected{ "a material set to cull nothing has no batch for its variant" };
            for (const bool dynamic : { false, true })
            {
                for (const auto& instance : dynamic ? instances.dynamicInstances() : instances.staticInstances())
                {
                    if (instance.material != material)
                        continue;
                    if (instance.drawBatch != *batch)
                        return std::unexpected{ std::format("a {} instance of a material set to cull nothing is in batch {}, its variant's is {}", dynamic ? "dynamic" : "static", instance.drawBatch, *batch) };
                    ++moved[dynamic ? 1 : 0];
                }
            }
            if (!hasGeometryPipeline(context.frameGraph, variant))
                return std::unexpected{ "the geometry pass has no pipeline for a material set to cull nothing" };
        }
        if (moved[0] == 0 || moved[1] == 0)
            return std::unexpected{ std::format("materials set to cull nothing have {} static and {} dynamic instances, expected some of each", moved[0], moved[1]) };
        std::println("Variant change verified: {} material(s) set to cull nothing, {} static and {} dynamic instance(s) in their new batches, drawn with their pipelines",
            m_culled.size(), moved[0], moved[1]);
        return {};
    }

    world::Entity m_helmet;                                  // The holder of the model instance the scene file holds
    world::Entity m_copy;                                    // The dynamic copy added with cull nothing
    world::Entity m_addedModel;                              // The holder of the model instance loaded later
    std::uint32_t m_staticDrawn{ 0 };                        // Drawable static entities before the last change
    std::vector<std::shared_ptr<assets::Material>> m_culled; // The materials set to cull nothing
};

const RegisterSceneCheck<MutationCheck> registered{ {
    .name = "mutation",
    .summary = "models loaded and destroyed, materials edited and DynamicTag changed while frames are in flight",
    .frames = 150, // The last change comes at frame 140
    .labelsGpuDriven = { "long" },
} };
}
}
