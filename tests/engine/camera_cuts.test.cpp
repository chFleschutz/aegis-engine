#include <doctest/doctest.h>

import std;
import aegis.engine;
import aegis.world;

namespace
{
using aegis::detail::CameraCuts;
using aegis::detail::CameraSource;

const std::string view{ "View" };

// One frame with the one view: whether its camera is a cut.
auto frame(CameraCuts& cuts, const CameraSource& source, bool drawn = true, bool shellCut = false) -> bool
{
    cuts.beginFrame();
    const bool cut = cuts.follow(view, source, shellCut);
    if (drawn)
        cuts.frameDrawn();
    return cut;
}

// One drawn frame without the view.
void frameWithoutView(CameraCuts& cuts)
{
    cuts.beginFrame();
    cuts.frameDrawn();
}
}

TEST_SUITE("engine::CameraCuts")
{
    constexpr bool notDrawn = false;

    TEST_CASE("an unchanged source cuts in its first frame only")
    {
        aegis::world::World world;
        const CameraSource main{ .world = &world, .mainCamera = world.registry().create("Camera") };
        const CameraSource shell{ .world = &world };

        for (const auto& source : { main, shell }) // The shell's camera may move: its source says nothing of where it is
        {
            CameraCuts cuts;
            CHECK(frame(cuts, source));
            CHECK_FALSE(frame(cuts, source));
            CHECK_FALSE(frame(cuts, source));
        }
    }

    TEST_CASE("another main camera, or the shell's instead of it, cuts once")
    {
        aegis::world::World world;
        const CameraSource first{ .world = &world, .mainCamera = world.registry().create("First") };
        const CameraSource second{ .world = &world, .mainCamera = world.registry().create("Second") };
        CameraCuts cuts;
        frame(cuts, first);

        for (const auto& source : { second, CameraSource{ .world = &world } })
        {
            CHECK(frame(cuts, source));
            CHECK_FALSE(frame(cuts, source));
        }
    }

    TEST_CASE("another shown world behind the same shell camera cuts")
    {
        aegis::world::World first;
        aegis::world::World second;
        CameraCuts cuts;
        frame(cuts, { .world = &first });

        CHECK(frame(cuts, { .world = &second }));
        CHECK_FALSE(frame(cuts, { .world = &second }));
    }

    TEST_CASE("a source that changed in a frame that was not drawn cuts in the next drawn one")
    {
        aegis::world::World first;
        aegis::world::World second;
        CameraCuts cuts;
        frame(cuts, { .world = &first });

        CHECK(frame(cuts, { .world = &second }, notDrawn));
        CHECK(frame(cuts, { .world = &second }, notDrawn));
        CHECK(frame(cuts, { .world = &second }));
        CHECK_FALSE(frame(cuts, { .world = &second }));
    }

    TEST_CASE("a source that changed only in frames that were not drawn doesn't cut")
    {
        aegis::world::World first;
        aegis::world::World second;
        CameraCuts cuts;
        frame(cuts, { .world = &first });
        frame(cuts, { .world = &second }, notDrawn);

        CHECK_FALSE(frame(cuts, { .world = &first }));
    }

    TEST_CASE("a cut the shell set in a frame that was not drawn holds for the next drawn one")
    {
        aegis::world::World world;
        const CameraSource source{ .world = &world };
        constexpr bool shellCut = true;
        CameraCuts cuts;
        frame(cuts, source);

        CHECK(frame(cuts, source, notDrawn, shellCut));
        CHECK(frame(cuts, source));
        CHECK_FALSE(frame(cuts, source));

        CHECK(frame(cuts, source, true, shellCut));
        CHECK_FALSE(frame(cuts, source));
    }

    TEST_CASE("a view that was not in the last drawn frame cuts when it comes back")
    {
        aegis::world::World world;
        const CameraSource source{ .world = &world };
        CameraCuts cuts;
        frame(cuts, source);

        SUBCASE("after a drawn frame without it")
        {
            frameWithoutView(cuts);
        }
        SUBCASE("though it was in one that was not drawn before it")
        {
            frame(cuts, source, notDrawn);
            frameWithoutView(cuts);
        }
        CHECK(frame(cuts, source));
    }

    TEST_CASE("a forgotten world's source cuts")
    {
        aegis::world::World forgotten;
        aegis::world::World other;
        const auto mainCamera = forgotten.registry().create("Camera");
        for (const auto& source : { CameraSource{ .world = &forgotten, .mainCamera = mainCamera }, CameraSource{ .world = &forgotten },
                 CameraSource{ .world = &forgotten, .ownWorld = true } })
        {
            CameraCuts cuts;
            frame(cuts, source);
            cuts.forget(other);
            CHECK_FALSE(frame(cuts, source));
            cuts.forget(forgotten);
            CHECK(frame(cuts, source)); // As a new world at its address with the same camera entity gives it
        }
    }
}
