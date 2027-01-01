module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.world;

namespace aegis::test
{
namespace
{
// Every view's draw counts on either geometry path (render_passes::viewDrawCounts), checked to list each view
// of the plan in its order: the default graph gives every view a geometry pass. The main view's come first.
auto planViewCounts(const FrameContext& context) -> std::expected<std::vector<render_passes::ViewDrawCounts>, std::string>
{
    const auto& plan = context.presentation.viewPlan();
    auto views = render_passes::viewDrawCounts(context.frameGraph, plan);
    const auto names = views | std::views::transform(&render_passes::ViewDrawCounts::view) | std::ranges::to<std::vector>();
    const auto planned = plan.views() | std::views::transform(&render_passes::ViewPlan::View::name) | std::ranges::to<std::vector>();
    if (names != planned)
        return std::unexpected{ std::format("the views counted are {}, the plan's {}", names, planned) };
    return views;
}

// Each view's counts as "<view> <drawn>/<culled>/<occluded>", or "<view> none" for one without a camera.
auto describeCounts(std::span<const render_passes::ViewDrawCounts> views) -> std::string
{
    std::string text;
    for (const auto& [view, counts] : views)
    {
        if (!text.empty())
            text += ", ";
        text += counts ? std::format("{} {}/{}/{}", view, counts->drawn, counts->culled, counts->occluded) : std::format("{} none", view);
    }
    return text;
}

// Whether 'frameGraph' culls a view in two phases (the GPU-driven path's main views), so it counts occlusion.
auto cullsOcclusion(const render_graph::FrameGraph& frameGraph) -> bool
{
    return std::ranges::any_of(frameGraph.passes(), [](const render_graph::RenderPass* pass) {
        const auto* culling = dynamic_cast<const render_passes::CullingPass*>(pass);
        return culling && culling->phase() == render_passes::OcclusionPhase::Second;
    });
}

// The counts as "<drawn> drawn, <culled> culled, <occluded> occluded".
auto describe(const render_passes::DrawCounts& counts) -> std::string
{
    return std::format("{} drawn, {} culled, {} occluded", counts.drawn, counts.culled, counts.occluded);
}

// What the main view's culling counts (#517, #519), with the cubes of "blend" in the scene, which count in neither.
class CullingCheck final : public BlendedCubesCheck
{
public:
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        if (auto blended = BlendedCubesCheck::beforeUpdate(context, frame); !blended)
            return blended;
        if (auto culled = checkCulling(context, frame); !culled)
            return culled;
        return checkOcclusion(context, frame);
    }

private:
    // Before the update: frame addFrame adds the engine's cube 5 m behind the main camera, as a static
    // entity; frame storeFrame finds it in the instance store. From then on the main view's counts (planViewCounts)
    // must follow it: the first counts that differ from those before the cube must count its instances culled and draw
    // what was drawn before. Waiting covers the GPU-driven path, whose counts lag by the frames in flight; the CPU-driven
    // path's are the last frame's. The comparison holds whichever batches the scene has.
    auto checkCulling(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t addFrame{ 5 };
        constexpr std::uint32_t storeFrame{ addFrame + 4 };
        constexpr std::uint32_t deadline{ storeFrame + 10 };
        if (frame < addFrame || frame > deadline || m_cullingVerified || (frame > addFrame && frame < storeFrame))
            return {};
        const auto views = planViewCounts(context);
        if (!views)
            return std::unexpected{ views.error() };
        const auto& counts = views->front().counts;
        if (!counts)
            return std::unexpected{ std::format("the main view has no counts in frame {}, although it has a camera", frame) };
        auto& registry = context.world.registry();
        const auto staticCount = context.instances(context.world).staticInstanceCount();
        if (frame == addFrame)
        {
            const auto camera = context.world.mainCamera();
            if (!camera)
                return std::unexpected{ std::format("{} has no main camera", run().scene) };
            m_cullingBefore = *counts;
            m_cullingStaticBefore = staticCount;
            const auto& view = registry.get<GlobalTransform>(camera);
            auto cube = instantiateLoaded(context.assets, context.world, assets::engine::cube);
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            registry.get<Transform>(*cube).location = view.location() - view.forward() * 5.0f;
            m_cullingAdded = 0;
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    ++m_cullingAdded;
                registry.markStaticDirty(entity);
            }
            if (m_cullingAdded == 0)
                return std::unexpected{ "the engine's cube has no mesh renderer" };
            return {};
        }

        if (frame == storeFrame && staticCount != m_cullingStaticBefore + m_cullingAdded)
            return std::unexpected{ std::format("{} static instances with the cube, expected {} + {}", staticCount, m_cullingStaticBefore, m_cullingAdded) };
        if (counts->drawn == m_cullingBefore.drawn && counts->culled == m_cullingBefore.culled && counts->occluded == m_cullingBefore.occluded)
        {
            if (frame == deadline)
            {
                return std::unexpected{ std::format("the main view still counts {} drawn and {} culled {} frames after the cube was added",
                    counts->drawn, counts->culled, deadline - addFrame) };
            }
            return {};
        }
        m_cullingVerified = true;
        if (counts->culled != m_cullingBefore.culled + m_cullingAdded || counts->drawn != m_cullingBefore.drawn || counts->occluded != m_cullingBefore.occluded)
        {
            return std::unexpected{ std::format("the main view counts {} with the cube behind the camera, {} before: expected {} more culled and the rest the same",
                describe(*counts), describe(m_cullingBefore), m_cullingAdded) };
        }
        // Every instance of a batch the G-buffer pass draws counts once; a blended one in neither count.
        std::uint32_t geometryInstances{ 0 };
        std::uint32_t blendedInstances{ 0 };
        for (const auto& batch : context.instances(context.world).batches())
        {
            if (render_passes::drawsInGBuffer(batch))
                geometryInstances += batch.instanceCount;
            else if (render_passes::drawsForward(batch))
                blendedInstances += batch.instanceCount;
        }
        if (counts->drawn + counts->culled + counts->occluded != geometryInstances)
        {
            return std::unexpected{ std::format("the main view counts {}, but the batches its G-buffer pass draws hold {} instances ({} blended ones count in none)",
                describe(*counts), geometryInstances, blendedInstances) };
        }
        std::println("Culling verified: a cube behind the main camera is culled from the main view, {} drawn, {} -> {} culled ({} blended instances in neither), counted by frame {}, {} after it was added. Per view, drawn/culled/occluded: {}",
            counts->drawn, m_cullingBefore.culled, counts->culled, blendedInstances, frame, frame - addFrame, describeCounts(*views));
        return {};
    }

    // On the GPU-driven path, before the update, once checkCulling is done: frame occluderFrame adds a large
    // opaque box (the engine's cube, scaled) 6 m in front of the main camera, and frame hiddenFrame, once the counts have
    // settled with it, a second cube 20 m in front, behind the box. Two-phase occlusion culling must then count the
    // second cube's instances occluded and leave the rest of the main view's counts as they were with the box alone.
    // The counts lag by the frames in flight, and the cube may first be drawn by phase 1 from a stale "VisibleLastFrame"
    // entry, so the check waits for the counts it expects until the deadline.
    auto checkOcclusion(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t occluderFrame{ 20 };
        constexpr std::uint32_t hiddenFrame{ occluderFrame + 8 };
        constexpr std::uint32_t deadline{ hiddenFrame + 16 };
        if (m_occlusionVerified || !cullsOcclusion(context.frameGraph))
            return {};
        if (frame < occluderFrame || frame > deadline)
            return {};
        if (!m_cullingVerified)
            return std::unexpected{ "the cube behind the camera was not counted culled first" };
        if (frame != occluderFrame && frame < hiddenFrame)
            return {};

        auto& registry = context.world.registry();
        const auto camera = context.world.mainCamera();
        if (!camera)
            return std::unexpected{ std::format("{} has no main camera", run().scene) };
        const auto& view = registry.get<GlobalTransform>(camera);
        // The engine's cube, 1 m across, at 'distance' in front of the main camera, scaled by 'scale', as a static entity.
        const auto addCube = [&](float distance, float scale) -> std::expected<std::uint32_t, std::string> {
            auto cube = context.assets.instantiateScene(context.world, assets::engine::cube, {});
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            auto& transform = registry.get<Transform>(*cube);
            transform.location = view.location() + view.forward() * distance;
            transform.scale = math::Float3{ scale };
            std::uint32_t renderers{ 0 };
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    ++renderers;
                registry.markStaticDirty(entity);
            }
            if (renderers == 0)
                return std::unexpected{ "the engine's cube has no mesh renderer" };
            return renderers;
        };

        if (frame == occluderFrame)
        {
            // 4 m across, from 4 m to 8 m: it covers the middle of the view, the second cube's footprint in the depth
            // pyramid included.
            if (auto added = addCube(6.0f, 4.0f); !added)
                return std::unexpected{ added.error() };
            return {};
        }

        const auto views = planViewCounts(context);
        if (!views)
            return std::unexpected{ views.error() };
        const auto& counts = views->front().counts;
        if (!counts)
            return std::unexpected{ std::format("the main view has no counts in frame {}, although it has a camera", frame) };
        if (frame == hiddenFrame)
        {
            m_occluderCounts = *counts;
            auto added = addCube(20.0f, 1.0f);
            if (!added)
                return std::unexpected{ added.error() };
            m_hiddenAdded = *added;
            return {};
        }

        const bool expected = counts->occluded == m_occluderCounts.occluded + m_hiddenAdded && counts->drawn == m_occluderCounts.drawn &&
                              counts->culled == m_occluderCounts.culled;
        if (!expected)
        {
            if (frame == deadline)
            {
                return std::unexpected{ std::format("the main view counts {} {} frames after a cube was added behind the box, {} with the box alone: expected {} more occluded and the rest the same",
                    describe(*counts), deadline - hiddenFrame, describe(m_occluderCounts), m_hiddenAdded) };
            }
            return {};
        }
        m_occlusionVerified = true;
        std::println("Occlusion culling verified: a cube behind a box in front of the main camera is counted occluded, {} with the box alone -> {}, by frame {}, {} after it was added",
            describe(m_occluderCounts), describe(*counts), frame, frame - hiddenFrame);
        return {};
    }

    render_passes::DrawCounts m_cullingBefore;  // The main view's counts before the cube
    std::size_t m_cullingStaticBefore{ 0 };     // The static instances before the cube
    std::uint32_t m_cullingAdded{ 0 };          // The cube's mesh renderers
    bool m_cullingVerified{ false };            // The counts followed the cube
    render_passes::DrawCounts m_occluderCounts; // The main view's counts with the box alone
    std::uint32_t m_hiddenAdded{ 0 };           // The hidden cube's mesh renderers
    bool m_occlusionVerified{ false };          // The hidden cube was counted occluded
};

const RegisterSceneCheck<CullingCheck> registered{ {
    .name = "culling",
    .summary = "a cube behind the camera is counted culled, and on the GPU-driven path one behind a box occluded",
    .framesGpuDriven = 50, // The occlusion check's deadline is frame 44
} };
}
}
