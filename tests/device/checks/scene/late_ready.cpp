module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.world;

namespace aegis::test
{
namespace
{
class LateReadyCheck final : public SceneCheck
{
public:
    // Before the update: frame 1 adds a static entity whose MeshRenderer names a reserved mesh slot, still
    // pending, and a scene mesh's material. Frame lateFillFrame checks that it was skipped meanwhile and fills the slot
    // with a scene mesh, as a load that finishes later would; the engine resyncs the static set before this frame's
    // update (AssetLibrary::takeReadied), so the next frame finds it in the instance store.
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        constexpr std::uint32_t addFrame{ 1 };
        constexpr std::uint32_t lateFillFrame{ 5 };
        constexpr assets::AssetId lateMesh{ 0x4c41544552454459 };
        auto& registry = context.world.registry();
        const auto staticCount = context.instances(context.world).staticInstanceCount();
        if (frame == addFrame)
        {
            for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
            {
                if (renderer.mesh && renderer.material)
                    m_lateSource = renderer;
            }
            if (!m_lateSource.mesh)
                return std::unexpected{ "the scene has no drawn mesh renderer" };
            m_lateBaseline = staticCount;
            const auto entity = registry.create("Late Mesh", math::Float3{ 0.0f, 0.0f, -50.0f });
            registry.add<MeshRenderer>(entity, MeshRenderer{ .mesh = context.assets.reserve<assets::StaticMesh>(lateMesh), .material = m_lateSource.material });
        }
        else if (frame == lateFillFrame)
        {
            if (staticCount != m_lateBaseline)
                return std::unexpected{ std::format("{} static instances with the mesh pending, {} before", staticCount, m_lateBaseline) };
            (void)context.assets.fill<assets::StaticMesh>(lateMesh, m_lateSource.mesh.shared());
        }
        else if (frame == lateFillFrame + 1)
        {
            if (staticCount != m_lateBaseline + 1)
                return std::unexpected{ std::format("{} static instances the frame after the mesh filled, expected {}", staticCount, m_lateBaseline + 1) };
            std::println("Late-ready verified: a pending static mesh is drawn the frame its slot fills, {} -> {} static instances", m_lateBaseline, staticCount);
        }
        return {};
    }

    void onShutdown() override { m_lateSource = {}; }

private:
    MeshRenderer m_lateSource;       // A drawn renderer of the scene
    std::size_t m_lateBaseline{ 0 }; // The static instances before
};

const RegisterSceneCheck<LateReadyCheck> registered{ {
    .name = "late-ready",
    .summary = "a static renderer whose mesh is pending is drawn once the mesh's slot fills",
    .frames = 10,
} };
}
}
