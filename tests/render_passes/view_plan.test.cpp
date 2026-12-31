#include <doctest/doctest.h>

import std;
import aegis.render_passes.scene;
import aegis.rhi;

namespace
{
using namespace aegis::render_passes;

// The views that draw into "ShadowAtlas": the spot shadow views, then each point light's faces.
constexpr std::uint32_t tileViews = maxShadowedSpotLights + maxShadowedPointLights * pointShadowFaces;
}

TEST_SUITE("render_passes::ViewPlan")
{
    TEST_CASE("without main views one main view follows the output, unshadowed")
    {
        for (const auto& plan : { ViewPlan{}, ViewPlan::create({}) })
        {
            REQUIRE(plan.views().size() == 1);
            CHECK(plan.view(0).name == names::mainView);
            CHECK_FALSE(plan.view(0).extent.has_value());
            CHECK(plan.view(0).kind == ViewKind::Main);
            CHECK_FALSE(plan.view(0).shadow.has_value());
            CHECK_FALSE(plan.drawsShadowAtlas());
            CHECK(std::ranges::equal(plan.declarationOrder(), std::vector<std::uint32_t>{ 0 }));
        }
    }

    TEST_CASE("one shadowed main view is followed by its cascades, then the spot and point shadow views")
    {
        const auto plan = ViewPlan::create({ .shadows = true });
        REQUIRE(plan.views().size() == 1 + maxShadowCascades + tileViews);
        CHECK(plan.view(0).name == names::mainView);
        CHECK(plan.view(0).shadow == 1u);
        for (std::uint32_t cascade = 0; cascade < maxShadowCascades; ++cascade)
        {
            CAPTURE(cascade);
            const auto& view = plan.view(1 + cascade);
            CHECK(view.name == shadowViewName(names::mainView, cascade));
            CHECK(view.kind == ViewKind::Shadow);
            CHECK(view.extent == shadowMapExtent);
            CHECK_FALSE(view.shadow.has_value());
            CHECK_FALSE(view.tile.has_value());
        }
        for (std::uint32_t index = 0; index < maxShadowedSpotLights; ++index)
        {
            CAPTURE(index);
            const auto& view = plan.view(1 + maxShadowCascades + index);
            CHECK(view.name == spotShadowViewName(index));
            CHECK(view.kind == ViewKind::Shadow);
            CHECK(view.extent == shadowTileExtent);
            CHECK(view.tile == spotShadowTile(index));
        }
        for (std::uint32_t light = 0; light < maxShadowedPointLights; ++light)
        {
            for (std::uint32_t face = 0; face < pointShadowFaces; ++face)
            {
                CAPTURE(light);
                CAPTURE(face);
                const auto& view = plan.view(1 + maxShadowCascades + maxShadowedSpotLights + light * pointShadowFaces + face);
                CHECK(view.name == pointShadowViewName(light, face));
                CHECK(view.kind == ViewKind::Shadow);
                CHECK(view.extent == shadowTileExtent);
                CHECK(view.tile == pointShadowTile(light, face));
            }
        }
        CHECK(plan.view(plan.views().size() - 1).name == "PointShadow1Face5");
        CHECK(plan.drawsShadowAtlas());
    }

    TEST_CASE("two editor views each get their cascades and share the spot and point shadow views")
    {
        const auto plan = ViewPlan::create({
            .views = { { .name = "Edit", .extent = aegis::rhi::Extent2D{ 640, 480 } }, { .name = "Play", .extent = aegis::rhi::Extent2D{ 320, 240 } } },
            .shadows = true,
        });
        REQUIRE(plan.views().size() == 2 + 2 * maxShadowCascades + tileViews);
        CHECK(plan.view(0).name == "Edit");
        CHECK(plan.view(0).extent == aegis::rhi::Extent2D{ 640, 480 });
        CHECK(plan.view(0).shadow == 2u);
        CHECK(plan.view(1).name == "Play");
        CHECK(plan.view(1).extent == aegis::rhi::Extent2D{ 320, 240 });
        CHECK(plan.view(1).shadow == 2u + maxShadowCascades);
        CHECK(plan.view(2).name == "EditShadow0");
        CHECK(plan.view(2 + maxShadowCascades - 1).name == "EditShadow3");
        CHECK(plan.view(2 + maxShadowCascades).name == "PlayShadow0");
        const auto tiles = std::ranges::count_if(plan.views(), [](const ViewPlan::View& view) { return view.tile.has_value(); });
        CHECK(tiles == tileViews);
    }

    TEST_CASE("a view with a world of its own has no cascades")
    {
        const auto plan = ViewPlan::create({ .views = { { .name = "Preview", .ownWorld = true }, { .name = "Main" } }, .shadows = true });
        REQUIRE(plan.views().size() == 2 + maxShadowCascades + tileViews);
        CHECK(plan.view(0).ownWorld);
        CHECK_FALSE(plan.view(0).shadow.has_value());
        CHECK_FALSE(plan.view(1).ownWorld);
        CHECK(plan.view(1).shadow == 2u);
        CHECK(plan.view(2).name == "MainShadow0");
        CHECK(plan.cascadeOf(2)->view == 1u);
        CHECK(std::ranges::none_of(plan.views() | std::views::drop(2), &ViewPlan::View::ownWorld));
    }

    TEST_CASE("the spot and point shadow views are declared first, then the cascades, then the main views")
    {
        const auto plan = ViewPlan::create({ .views = { { .name = "Edit" }, { .name = "Play" } }, .shadows = true });
        const auto order = plan.declarationOrder();
        REQUIRE(order.size() == plan.views().size());
        const auto cascades = 2 * maxShadowCascades;
        const auto tiles = static_cast<std::uint32_t>(2 + cascades);
        for (std::uint32_t i = 0; i < tileViews; ++i)
            CHECK(order[i] == tiles + i);
        for (std::uint32_t i = 0; i < cascades; ++i)
            CHECK(order[tileViews + i] == 2 + i);
        CHECK(order[tileViews + cascades] == 0u);
        CHECK(order[tileViews + cascades + 1] == 1u);
    }

    TEST_CASE("a cascade names its main view and its layer")
    {
        const auto plan = ViewPlan::create({ .views = { { .name = "Edit" }, { .name = "Play" } }, .shadows = true });
        for (std::uint32_t main = 0; main < 2; ++main)
        {
            for (std::uint32_t cascade = 0; cascade < maxShadowCascades; ++cascade)
            {
                CAPTURE(main);
                CAPTURE(cascade);
                const auto found = plan.cascadeOf(*plan.view(main).shadow + cascade);
                REQUIRE(found.has_value());
                CHECK(found->view == main);
                CHECK(found->cascade == cascade);
            }
            CHECK_FALSE(plan.cascadeOf(main).has_value());
        }
        CHECK_FALSE(plan.cascadeOf(2 + 2 * maxShadowCascades).has_value()); // A spot shadow view
    }

    TEST_CASE("the frame scene's views are the plan's, in its order, without cameras")
    {
        const auto plan = ViewPlan::create({ .views = { { .name = "Edit" }, { .name = "Play", .extent = aegis::rhi::Extent2D{ 320, 240 } } }, .shadows = true });
        const auto sceneViews = plan.sceneViews();
        REQUIRE(sceneViews.size() == plan.views().size());
        for (std::uint32_t i = 0; i < sceneViews.size(); ++i)
        {
            CAPTURE(i);
            CHECK(sceneViews[i].name == plan.view(i).name);
            CHECK(sceneViews[i].extent == plan.view(i).extent);
            CHECK(sceneViews[i].kind == plan.view(i).kind);
            CHECK(sceneViews[i].shadow == plan.view(i).shadow);
            CHECK(sceneViews[i].tile == plan.view(i).tile);
            CHECK_FALSE(sceneViews[i].camera.has_value());
        }
    }
}
