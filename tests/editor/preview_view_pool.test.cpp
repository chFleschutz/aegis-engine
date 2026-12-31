#include <doctest/doctest.h>

import std;
import aegis.editor.core;

namespace
{
using aegis::editor::PreviewViewPool;
using PreviewId = PreviewViewPool::PreviewId;
using Names = std::vector<std::string>;

constexpr PreviewId a{ 1 };
constexpr PreviewId b{ 2 };
constexpr PreviewId c{ 3 };

// A frame that draws 'previews'
void frame(PreviewViewPool& pool, std::initializer_list<PreviewId> previews, bool covered = false)
{
    for (const auto preview : previews)
        pool.drawn(preview);
    pool.endFrame(covered);
}

auto names(const PreviewViewPool& pool) -> Names
{
    Names found;
    for (const auto& view : pool.views())
        found.push_back(view.name);
    return found;
}

// The name of the view 'preview' has; empty without one
auto viewName(const PreviewViewPool& pool, PreviewId preview) -> std::string
{
    const auto* view = pool.viewOf(preview);
    return view ? view->name : std::string{};
}
}

TEST_SUITE("editor::PreviewViewPool")
{
    TEST_CASE("has no view until a preview was drawn")
    {
        PreviewViewPool pool;
        frame(pool, {});
        CHECK(pool.views().empty());

        pool.drawn(a);
        CHECK(pool.viewOf(a) == nullptr); // Given out at the end of the frame
        pool.endFrame(false);
        CHECK(viewName(pool, a) == "Preview");
    }

    TEST_CASE("a preview keeps its view while it is drawn, also twice in a frame")
    {
        PreviewViewPool pool;
        for (std::uint32_t i = 0; i < 3 * PreviewViewPool::idleFrames; ++i)
            frame(pool, { a, a });
        CHECK(names(pool) == Names{ "Preview" });
        CHECK(viewName(pool, a) == "Preview");
    }

    TEST_CASE("two previews drawn at once have a view each")
    {
        PreviewViewPool pool;
        frame(pool, { a, b });
        CHECK(viewName(pool, a) == "Preview");
        CHECK(viewName(pool, b) == "Preview2");
    }

    TEST_CASE("a tab that comes to the front takes over the view of the one behind it")
    {
        PreviewViewPool pool;
        frame(pool, { a });
        frame(pool, { b });
        CHECK(names(pool) == Names{ "Preview" });
        CHECK(viewName(pool, b) == "Preview");
        CHECK(pool.viewOf(a) == nullptr);
        frame(pool, { a });
        CHECK(names(pool) == Names{ "Preview" });
        CHECK(viewName(pool, a) == "Preview");
    }

    TEST_CASE("a hand-over leaves the other previews' views alone")
    {
        PreviewViewPool pool;
        frame(pool, { a, b });
        frame(pool, { c, b }); // c in front of a, b in a window of its own
        CHECK(names(pool) == Names{ "Preview", "Preview2" });
        CHECK(viewName(pool, c) == "Preview");
        CHECK(viewName(pool, b) == "Preview2");
    }

    TEST_CASE("a preview closed in the frame it was drawn gets no view and frees the one it had")
    {
        PreviewViewPool pool;
        pool.drawn(a);
        pool.remove(a);
        pool.endFrame(false);
        CHECK(pool.views().empty());

        frame(pool, { b });
        pool.drawn(b);
        pool.remove(b);
        CHECK(pool.viewOf(b) == nullptr);
        pool.endFrame(false);
        REQUIRE(names(pool) == Names{ "Preview" });
        CHECK_FALSE(pool.views().front().preview.has_value());
    }

    TEST_CASE("a free view leaves after the idle frames")
    {
        PreviewViewPool pool;
        frame(pool, { a });
        for (std::uint32_t i = 0; i < PreviewViewPool::idleFrames; ++i)
        {
            frame(pool, {});
            REQUIRE(pool.views().size() == 1);
            CHECK_FALSE(pool.views().front().preview.has_value());
        }
        frame(pool, {});
        CHECK(pool.views().empty());
    }

    TEST_CASE("a free view that is taken over starts its idle frames again")
    {
        PreviewViewPool pool;
        frame(pool, { a });
        for (std::uint32_t i = 0; i < PreviewViewPool::idleFrames; ++i)
            frame(pool, {});
        frame(pool, { b }); // In the frame it would have left
        CHECK(viewName(pool, b) == "Preview");
        for (std::uint32_t i = 0; i < PreviewViewPool::idleFrames; ++i)
            frame(pool, {});
        CHECK(pool.views().size() == 1);
    }

    TEST_CASE("full viewport frees the views but lets none leave or join")
    {
        PreviewViewPool pool;
        frame(pool, { a });
        for (std::uint32_t i = 0; i < 3 * PreviewViewPool::idleFrames; ++i)
            frame(pool, { a, b }, true);
        CHECK(names(pool) == Names{ "Preview" });
        CHECK(pool.viewOf(a) == nullptr);

        frame(pool, { a });
        CHECK(names(pool) == Names{ "Preview" });
        CHECK(viewName(pool, a) == "Preview");
    }

    TEST_CASE("a view that joins takes the lowest free name")
    {
        PreviewViewPool pool;
        frame(pool, { a, b, c });
        CHECK(names(pool) == Names{ "Preview", "Preview2", "Preview3" });
        for (std::uint32_t i = 0; i <= PreviewViewPool::idleFrames; ++i)
            frame(pool, { a, c });
        CHECK(names(pool) == Names{ "Preview", "Preview3" });
        frame(pool, { a, b, c });
        CHECK(viewName(pool, b) == "Preview2");
        CHECK(viewName(pool, c) == "Preview3");
    }
}
