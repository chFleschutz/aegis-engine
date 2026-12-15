#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.rhi;
import aegis.ui;
import aegis.ui.render;

namespace
{
using namespace aegis;
using namespace aegis::ui;
using detail::CanvasDraw;
using detail::CanvasQuads;

// A ready texture reference to a texture that is never touched: the packer only uses its address as a key, so it points
// at a byte of this file and frees nothing.
std::byte textureStandIn{};
auto texture() -> assets::AssetRef<assets::Texture>
{
    const std::shared_ptr<assets::Texture> object{ reinterpret_cast<assets::Texture*>(&textureStandIn), [](assets::Texture*) {} };
    return assets::AssetRef<assets::Texture>::ready(assets::AssetId{ 7 }, object);
}

auto font() -> assets::AssetRef<Font>
{
    return assets::AssetRef<Font>::ready(assets::AssetId{ 9 }, ControlTree::defaultFont());
}

auto rect(float x, float y, float width, float height) -> Rect
{
    return { .position = { x, y }, .size = { width, height } };
}

auto flat(DrawList& list, const Rect& at) -> void
{
    list.addStyleBox(at, FlatStyleBox{ .fillColor = { 1.0f, 0.0f, 0.0f, 1.0f } });
}

auto pack(std::initializer_list<const DrawList*> lists, const std::unordered_map<const assets::Texture*, CanvasTexture>& textures = {},
    const detail::AtlasLookup& atlases = {}) -> CanvasQuads
{
    CanvasQuads quads;
    detail::packCanvasQuads(std::span<const DrawList* const>{ lists.begin(), lists.size() }, textures, atlases, quads);
    return quads;
}

auto approx(const math::Float4& value, float x, float y, float z, float w) -> bool
{
    return value.x == doctest::Approx(x) && value.y == doctest::Approx(y) && value.z == doctest::Approx(z) && value.w == doctest::Approx(w);
}
}

TEST_SUITE("ui_render::canvas_quads")
{
    TEST_CASE("Unclipped commands of several draw lists share one draw")
    {
        DrawList first;
        flat(first, rect(0, 0, 10, 10));
        DrawList second;
        flat(second, rect(5, 5, 10, 10));
        flat(second, rect(8, 8, 10, 10));

        const auto quads = pack({ &first, &second });
        REQUIRE(quads.quads.size() == 3);
        CHECK(quads.draws == std::vector{ CanvasDraw{ .firstQuad = 0, .quadCount = 3 } });
        CHECK(quads.quads[0].kind == CanvasQuadKind::Flat);
        CHECK(quads.quads[2].position.x == 8.0f);
    }

    TEST_CASE("A flat style box keeps its radii, border and shadow")
    {
        DrawList list;
        list.addStyleBox(rect(10, 20, 100, 50), FlatStyleBox{
                                                    .fillColor = { 0.1f, 0.2f, 0.3f, 0.4f },
                                                    .cornerRadius = { 1.0f, 2.0f, 3.0f, 4.0f },
                                                    .borderWidth = 5.0f,
                                                    .borderColor = { 1.0f, 1.0f, 0.0f, 1.0f },
                                                    .shadowColor = { 0.0f, 0.0f, 0.0f, 0.5f },
                                                    .shadowSize = 6.0f,
                                                    .shadowOffset = { 2.0f, 3.0f },
                                                });
        const auto quads = pack({ &list });
        REQUIRE(quads.quads.size() == 1);
        const auto& quad = quads.quads.front();
        CHECK(approx(quad.color, 0.1f, 0.2f, 0.3f, 0.4f));
        CHECK(approx(quad.corners, 1.0f, 2.0f, 3.0f, 4.0f));
        CHECK(approx(quad.secondColor, 1.0f, 1.0f, 0.0f, 1.0f));
        CHECK(quad.borderWidth == 5.0f);
        CHECK(quad.shadowSize == 6.0f);
        CHECK(quad.shadowOffset.y == 3.0f);
    }

    TEST_CASE("Each clip change starts a draw, and nested clips intersect")
    {
        DrawList list;
        flat(list, rect(0, 0, 10, 10));
        list.pushClip(rect(0, 0, 100, 100));
        flat(list, rect(1, 1, 10, 10));
        list.pushClip(rect(50, 50, 100, 100));
        flat(list, rect(2, 2, 10, 10));
        list.popClip();
        flat(list, rect(3, 3, 10, 10));
        list.popClip();
        flat(list, rect(4, 4, 10, 10));

        const auto quads = pack({ &list });
        REQUIRE(quads.draws.size() == 5);
        CHECK(quads.draws[0] == CanvasDraw{ .firstQuad = 0, .quadCount = 1 });
        CHECK(quads.draws[1] == CanvasDraw{ .firstQuad = 1, .quadCount = 1, .clip = rect(0, 0, 100, 100) });
        CHECK(quads.draws[2] == CanvasDraw{ .firstQuad = 2, .quadCount = 1, .clip = rect(50, 50, 50, 50) });
        CHECK(quads.draws[3] == CanvasDraw{ .firstQuad = 3, .quadCount = 1, .clip = rect(0, 0, 100, 100) });
        CHECK(quads.draws[4] == CanvasDraw{ .firstQuad = 4, .quadCount = 1 });
    }

    TEST_CASE("A clip with nothing drawn under it adds no draw")
    {
        DrawList list;
        flat(list, rect(0, 0, 10, 10));
        list.pushClip(rect(0, 0, 5, 5));
        list.popClip();
        flat(list, rect(1, 1, 10, 10));

        const auto quads = pack({ &list });
        CHECK(quads.draws == std::vector{ CanvasDraw{ .firstQuad = 0, .quadCount = 2 } });
    }

    TEST_CASE("A draw list starts unclipped after one that leaves a clip pushed")
    {
        DrawList first;
        first.pushClip(rect(0, 0, 5, 5));
        flat(first, rect(0, 0, 10, 10));
        DrawList second;
        flat(second, rect(1, 1, 10, 10));

        const auto quads = pack({ &first, &second });
        REQUIRE(quads.draws.size() == 2);
        CHECK(quads.draws[0].clip == rect(0, 0, 5, 5));
        CHECK_FALSE(quads.draws[1].clip.has_value());
    }

    TEST_CASE("A texture missing from the frame's textures draws nothing")
    {
        DrawList list;
        list.addTexture(rect(0, 0, 10, 10), texture(), { 1.0f, 1.0f, 1.0f, 1.0f });
        CHECK(pack({ &list }).quads.empty());
        CHECK(pack({ &list }).draws.empty());
    }

    TEST_CASE("A texture style box is cut at its slice margins, scaled with the tree")
    {
        DrawList list;
        list.setScale(2.0f);
        const auto ref = texture();
        list.addStyleBox(rect(0, 0, 200, 100), TextureStyleBox{ .texture = ref, .sliceMargins = { 4.0f, 8.0f, 4.0f, 8.0f }, .tint = { 0.5f, 0.5f, 0.5f, 1.0f } });
        const std::unordered_map<const assets::Texture*, CanvasTexture> textures{
            { ref.get(), CanvasTexture{ .descriptor = { 3 }, .size = { 16.0f, 32.0f } } },
        };

        const auto quads = pack({ &list }, textures);
        REQUIRE(quads.quads.size() == 1);
        const auto& quad = quads.quads.front();
        CHECK(quad.kind == CanvasQuadKind::Texture);
        CHECK(quad.image.index == 3);
        CHECK(approx(quad.corners, 8.0f, 16.0f, 8.0f, 16.0f));
        CHECK(approx(quad.uv, 0.25f, 0.25f, 0.25f, 0.25f));
        CHECK(approx(quad.color, 0.5f, 0.5f, 0.5f, 1.0f));
    }

    TEST_CASE("Slice margins wider than the rectangle shrink to fit it")
    {
        DrawList list;
        const auto ref = texture();
        list.addStyleBox(rect(0, 0, 10, 100), TextureStyleBox{ .texture = ref, .sliceMargins = { 6.0f, 2.0f, 14.0f, 2.0f } });
        const std::unordered_map<const assets::Texture*, CanvasTexture> textures{
            { ref.get(), CanvasTexture{ .descriptor = { 1 }, .size = { 40.0f, 40.0f } } },
        };

        const auto quads = pack({ &list }, textures);
        REQUIRE(quads.quads.size() == 1);
        CHECK(approx(quads.quads.front().corners, 3.0f, 2.0f, 7.0f, 2.0f));
    }

    TEST_CASE("A plain texture has no slices")
    {
        DrawList list;
        const auto ref = texture();
        list.addTexture(rect(0, 0, 10, 10), ref, { 1.0f, 0.0f, 0.0f, 1.0f });
        const std::unordered_map<const assets::Texture*, CanvasTexture> textures{ { ref.get(), CanvasTexture{ .descriptor = { 1 }, .size = { 8.0f, 8.0f } } } };

        const auto quads = pack({ &list }, textures);
        REQUIRE(quads.quads.size() == 1);
        CHECK(approx(quads.quads.front().corners, 0.0f, 0.0f, 0.0f, 0.0f));
        CHECK(approx(quads.quads.front().uv, 0.0f, 0.0f, 0.0f, 0.0f));
    }

    TEST_CASE("A texture gets a draw of nine slices' vertices between draws of one quad's")
    {
        CHECK(detail::verticesPerQuad(CanvasQuadKind::Flat) == 6);
        CHECK(detail::verticesPerQuad(CanvasQuadKind::Glyph) == 6);
        CHECK(detail::verticesPerQuad(CanvasQuadKind::Texture) == 54);

        DrawList list;
        const auto ref = texture();
        flat(list, rect(0, 0, 10, 10));
        list.addTexture(rect(0, 0, 10, 10), ref, { 1.0f, 1.0f, 1.0f, 1.0f });
        list.addTexture(rect(10, 0, 10, 10), ref, { 1.0f, 1.0f, 1.0f, 1.0f });
        flat(list, rect(20, 0, 10, 10));
        list.pushClip(rect(0, 0, 50, 50));
        list.addTexture(rect(30, 0, 10, 10), ref, { 1.0f, 1.0f, 1.0f, 1.0f });
        list.popClip();
        const std::unordered_map<const assets::Texture*, CanvasTexture> textures{ { ref.get(), CanvasTexture{ .descriptor = { 1 }, .size = { 8.0f, 8.0f } } } };

        const auto quads = pack({ &list }, textures);
        REQUIRE(quads.quads.size() == 5);
        CHECK(quads.draws == std::vector{
                                 CanvasDraw{ .firstQuad = 0, .quadCount = 1, .verticesPerQuad = 6 },
                                 CanvasDraw{ .firstQuad = 1, .quadCount = 2, .verticesPerQuad = 54 },
                                 CanvasDraw{ .firstQuad = 3, .quadCount = 1, .verticesPerQuad = 6 },
                                 CanvasDraw{ .firstQuad = 4, .quadCount = 1, .verticesPerQuad = 54, .clip = rect(0, 0, 50, 50) },
                             });
    }

    TEST_CASE("Glyphs take their atlas rectangles as uv of the atlas image")
    {
        const auto ref = font();
        const auto layout = TextLayout::create(*ref, { .text = "AV", .fontSize = 20.0f });
        REQUIRE(layout.glyphs.size() == 2);
        DrawList list;
        list.addText({ 10.0f, 20.0f }, layout, ref, 20.0f, { 1.0f, 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, 2.0f);
        const auto& atlas = ref->atlas();

        SUBCASE("drawn with the atlas's image")
        {
            const detail::AtlasLookup atlases = [&](const Font&) {
                return std::optional{ AtlasImage{ .descriptor = { 5 }, .width = atlas.width(), .height = atlas.height() } };
            };
            const auto quads = pack({ &list }, {}, atlases);
            REQUIRE(quads.quads.size() == 2);
            const auto& quad = quads.quads.front();
            const auto& glyph = layout.glyphs.front().atlasRect;
            CHECK(quad.kind == CanvasQuadKind::Glyph);
            CHECK(quad.image.index == 5);
            CHECK(quad.borderWidth == 2.0f);
            CHECK(quad.uv.x == doctest::Approx(static_cast<float>(glyph.x) / static_cast<float>(atlas.width())));
            CHECK(quad.uv.w == doctest::Approx(static_cast<float>(glyph.y + glyph.height) / static_cast<float>(atlas.height())));
        }
        SUBCASE("left out without an image")
        {
            CHECK(pack({ &list }, {}, [](const Font&) { return std::optional<AtlasImage>{}; }).quads.empty());
        }
    }

    TEST_CASE("A scissor rectangle rounds outwards and is cut to the view")
    {
        const rhi::Extent2D view{ 100, 50 };
        CHECK(detail::scissorRect(std::nullopt, view) == rhi::Rect2D{ .extent = view });
        CHECK(detail::scissorRect(rect(10.5f, 4.2f, 20.0f, 10.0f), view) == rhi::Rect2D{ .x = 10, .y = 4, .extent = { 21, 11 } });
        CHECK(detail::scissorRect(rect(-10.0f, 40.0f, 30.0f, 30.0f), view) == rhi::Rect2D{ .x = 0, .y = 40, .extent = { 20, 10 } });
        CHECK(detail::scissorRect(rect(200.0f, 0.0f, 10.0f, 10.0f), view).extent == rhi::Extent2D{ 0, 0 });
        CHECK(detail::scissorRect(rect(10.0f, 10.0f, 0.0f, 10.0f), view).extent == rhi::Extent2D{ 0, 0 });
    }
}
