module aegis.test;

import std;
import aegis.engine;
import aegis.render_graph;
import aegis.render_passes;

namespace aegis::test
{
namespace
{
// The frame whose reply steps the graph revision; the frame graph is rebuilt before the next one.
constexpr std::uint32_t graphRevisionFrame{ 10 };

// The shell's graph revision (ShellReply::graphRevision), set from onStartup on and stepped once, rebuilds the frame graph
// exactly once more: not for onStartup's revision, nor for the same one again.
class GraphRevisionCheck final : public SceneCheck
{
public:
    // Not 0 from the start, so the first frame rebuilds unless the graph was built for this one
    auto onStartup(Engine& /*engine*/, ShellReply& first) -> std::expected<void, std::string> override
    {
        first.graphRevision = m_graphRevision;
        return {};
    }

    // Declares nothing of its own: counts the builds, once per main view
    auto buildGraph(render_graph::GraphBuilder& /*graph*/, const render_passes::DefaultPassesDesc& /*desc*/,
        const render_passes::ViewContext& /*view*/, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        m_builds.push_back(frame);
        return {};
    }

    auto afterUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        if (frame == graphRevisionFrame)
            ++m_graphRevision;
        context.reply.graphRevision = m_graphRevision;
        return {};
    }

    // Built before the first frame, and as many times again (once per main view) in the frame after the revision stepped
    auto afterRun() -> std::expected<void, std::string> override
    {
        const auto first = std::ranges::count(m_builds, 0u);
        const auto rebuilt = std::ranges::count(m_builds, graphRevisionFrame + 1);
        if (first == 0 || rebuilt != first || std::cmp_not_equal(m_builds.size(), first + rebuilt))
        {
            return std::unexpected{ std::format("Shell::buildGraph ran {} times before frame 0's onFrame (the build before the loop and any rebuild of frame 0), {} in frame {} after the revision stepped, {} in all",
                first, rebuilt, graphRevisionFrame + 1, m_builds.size()) };
        }
        std::println("Graph revision verified: the frame graph was rebuilt once, in frame {}, for {} main view(s)", graphRevisionFrame + 1, first);
        return {};
    }

private:
    std::uint64_t m_graphRevision{ 1 };
    std::vector<std::uint32_t> m_builds; // For each buildGraph call, the frame it ran before
};

const RegisterSceneCheck<GraphRevisionCheck> registered{ {
    .name = "graph-revision",
    .summary = "a stepped graph revision rebuilds the frame graph once",
} };
}
}
