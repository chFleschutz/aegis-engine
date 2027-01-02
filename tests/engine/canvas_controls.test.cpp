#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.engine;
import aegis.paths;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.ui;
import aegis.world;
import test_support;

// What a script asks about the controls of a canvas (ui::find, ui::pressed and its siblings), and the assets that the
// canvas system requests for what a script changes in them.

namespace
{
using namespace aegis;

constexpr std::string_view menuText{ R"({
  "type": "UiDocument",
  "id": "00000000000000aa",
  "version": 1,
  "types": { "Button": 1, "Control": 1, "Label": 1, "TextureRect": 1 },
  "root": {
    "id": "0000000000000001", "name": "Root", "type": "Control",
    "children": [
      { "id": "0000000000000002", "name": "Menu", "type": "Control",
        "children": [
          { "id": "0000000000000003", "name": "Resume", "type": "Button" },
          { "id": "0000000000000004", "name": "Title", "type": "Label" },
          { "id": "0000000000000005", "name": "Icon", "type": "TextureRect" }
        ] }
    ]
  }
})" };

// An asset type of a game that registered no loader for it
struct Voice
{
    static constexpr std::string_view assetType{ "Voice" };
};

// A game's control that names one
class Speaker : public ui::Control
{
public:
    assets::AssetRef<Voice> voice;
};

// A world whose canvases show the menu above, once update() made their control trees
class Canvases
{
public:
    Canvases()
    {
        REQUIRE(ui::registerControls(m_types));
        auto speaker = ui::registerControl<Speaker>(m_types, "Speaker");
        REQUIRE(speaker);
        REQUIRE(speaker->field("voice", &Speaker::voice).status());
        auto document = serialize::parseUiDocument(menuText, m_types);
        REQUIRE_MESSAGE(document, (document ? std::string{} : serialize::describe(document.error())));
        m_menu = std::make_shared<serialize::UiDocument>(std::move(*document));
        std::filesystem::create_directories(paths::projectContent(m_project.path()));
        auto library = openProjectStore({ .project = m_project.path(), .engineContent = paths::content() }, nullptr).and_then([this](auto store) {
            return AssetLibrary::create(std::move(store), m_types);
        });
        REQUIRE_MESSAGE(library, (library ? std::string{} : describe(library.error())));
        m_library.emplace(std::move(*library));
        world.addSystem<UiCanvasSystem>(*m_library, m_types);
    }

    // An entity whose canvas shows the menu from the next update on
    auto add(std::string name) -> Entity
    {
        const Entity entity{ world.registry(), world.registry().create(std::move(name)) };
        entity.add<UiCanvas>().document = assets::AssetRef<serialize::UiDocument>::ready(assets::AssetId{ 0xaa }, m_menu);
        return entity;
    }

    void emit(CanvasEvent event)
    {
        std::visit([this](auto& each) { world.registry().events().emit(std::move(each)); }, event);
    }

private:
    test_support::TempFolder m_project{ "aegis-canvas-controls" };
    reflect::TypeRegistry m_types;
    std::shared_ptr<serialize::UiDocument> m_menu;
    std::optional<AssetLibrary> m_library;

public:
    world::World world; // After what its canvas system refers to
};

// What one hook of a script read of the controls "Menu/A" and "Menu/B" of its entity's canvas, each answer once
struct ControlReader : scripting::Script
{
    bool readInStep{ false }; // In onFixedUpdate instead of onUpdate
    int presses{ 0 };
    int cancels{ 0 };
    int others{ 0 }; // Of "Menu/B"
    std::vector<float> values;
    std::vector<std::string> texts;
    std::vector<std::int32_t> items;

    void onUpdate(float) override
    {
        if (!readInStep)
            read(entity());
    }

    void onFixedUpdate(float) override
    {
        if (readInStep)
            read(entity());
    }

private:
    void read(Entity canvas)
    {
        presses += ui::pressed(canvas, "Menu/A") ? 1 : 0;
        cancels += ui::cancelled(canvas) ? 1 : 0;
        if (const auto value = ui::valueChanged(canvas, "Menu/A"))
            values.push_back(*value);
        if (auto text = ui::textSubmitted(canvas, "Menu/A"))
            texts.push_back(*std::move(text));
        if (const auto item = ui::itemActivated(canvas, "Menu/A"))
            items.push_back(*item);
        others += ui::pressed(canvas, "Menu/B") || ui::valueChanged(canvas, "Menu/B") || ui::textSubmitted(canvas, "Menu/B") || ui::itemActivated(canvas, "Menu/B") ? 1 : 0;
    }
};
}

TEST_SUITE("ui::find")
{
    TEST_CASE("gives the control at a path of the entity's own canvas, as its type or as any control")
    {
        Canvases canvases;
        const auto first = canvases.add("First");
        const auto second = canvases.add("Second");
        canvases.world.update(0.0f);

        const test_support::LogCapture capture;
        auto* title = ui::find<ui::Label>(first, "Menu/Title");
        REQUIRE(title != nullptr);
        CHECK(title == first.get<UiCanvas>().tree()->find("Menu/Title"));
        CHECK(ui::find(first, "Menu/Title") == title);
        CHECK(ui::find<ui::BaseButton>(first, "Menu/Resume") == first.get<UiCanvas>().tree()->find("Menu/Resume")); // A base
        CHECK(ui::find(first, "") == &first.get<UiCanvas>().tree()->root());

        auto* other = ui::find<ui::Label>(second, "Menu/Title");
        REQUIRE(other != nullptr);
        CHECK(other != title);
        CHECK(capture.warnings.empty());
    }

    TEST_CASE("is silent while the canvas has no control tree yet")
    {
        Canvases canvases;
        const auto canvas = canvases.add("Menu");
        const test_support::LogCapture capture;
        CHECK(ui::find<ui::Label>(canvas, "Menu/Title") == nullptr);
        CHECK(ui::find(canvas, "Menu/Titel") == nullptr);
        CHECK(capture.warnings.empty());

        canvases.world.update(0.0f);
        CHECK(ui::find<ui::Label>(canvas, "Menu/Title") != nullptr);
    }

    TEST_CASE("warns once about a path without a control, a control of another type and an entity without a canvas")
    {
        Canvases canvases;
        const auto canvas = canvases.add("Pause");
        auto& registry = canvases.world.registry();
        const Entity plain{ registry, registry.create("Crate") };
        canvases.world.update(0.0f);

        const test_support::LogCapture capture;
        for (int call = 0; call < 3; ++call)
        {
            CHECK(ui::find(canvas, "Menu/Titel") == nullptr);
            CHECK(ui::find<ui::Label>(canvas, "Menu/Resume") == nullptr);
            CHECK(ui::find(plain, "Menu/Title") == nullptr);
        }
        CHECK(capture.warnings == std::vector<std::string>{
                                      "Cannot find the control 'Menu/Titel': the canvas has none at that path (entity 'Pause')",
                                      "Cannot use the control 'Menu/Resume': it is of another type than the one asked for (entity 'Pause')",
                                      "Cannot find the control 'Menu/Title': the entity has no UiCanvas (entity 'Crate')",
                                  });
    }

    TEST_CASE("gives null and warns for an entity that is null or gone")
    {
        Canvases canvases;
        const auto gone = canvases.add("Gone");
        canvases.world.update(0.0f);
        auto& registry = canvases.world.registry();
        registry.destroy(gone);

        const test_support::LogCapture capture;
        for (const auto entity : { gone, Entity{ registry, {} }, Entity{} })
            CHECK(ui::find(entity, "Menu/Gone") == nullptr);
        CHECK(capture.count("Cannot find the control 'Menu/Gone': the entity has no UiCanvas") == 3);
    }
}

TEST_SUITE("ui::pressed and its siblings")
{
    TEST_CASE("tell what the control at a path of one canvas did, the last of several, and nothing of other controls")
    {
        Canvases canvases;
        const auto canvas = canvases.add("Canvas");
        const auto other = canvases.add("Other"); // With the same paths
        canvases.emit(ControlPressed{ .canvas = canvas, .path = "Menu/Press" });
        canvases.emit(ControlValueChanged{ .canvas = canvas, .path = "Menu/Value", .value = 0.25f });
        canvases.emit(ControlValueChanged{ .canvas = canvas, .path = "Menu/Value", .value = 0.0f });
        canvases.emit(ControlTextSubmitted{ .canvas = canvas, .path = "Menu/Text", .text = "Ada" });
        canvases.emit(ControlTextSubmitted{ .canvas = canvas, .path = "Menu/Text", .text = "" });
        canvases.emit(ControlItemActivated{ .canvas = canvas, .path = "Menu/Items", .index = 7 });
        canvases.emit(ControlItemActivated{ .canvas = canvas, .path = "Menu/Items", .index = 0 });
        canvases.emit(CanvasCancelled{ .canvas = canvas });
        CHECK_FALSE(ui::pressed(canvas, "Menu/Press")); // Read from the next update on
        canvases.world.update(0.0f);

        const test_support::LogCapture capture;
        CHECK(ui::pressed(canvas, "Menu/Press"));
        CHECK(ui::valueChanged(canvas, "Menu/Value") == std::optional{ 0.0f });
        CHECK(ui::textSubmitted(canvas, "Menu/Text") == std::optional<std::string>{ "" });
        CHECK(ui::itemActivated(canvas, "Menu/Items") == std::optional<std::int32_t>{ 0 });
        CHECK(ui::cancelled(canvas));

        for (const std::string_view path : { "Menu", "Press", "Menu/Press/Icon", "" })
        {
            CAPTURE(path);
            CHECK_FALSE(ui::pressed(canvas, path));
            CHECK_FALSE(ui::valueChanged(canvas, path));
            CHECK_FALSE(ui::textSubmitted(canvas, path));
            CHECK_FALSE(ui::itemActivated(canvas, path));
        }
        CHECK_FALSE(ui::pressed(canvas, "Menu/Value")); // Another event of its
        const auto silent = [&](Entity entity) {
            return !ui::pressed(entity, "Menu/Press") && !ui::valueChanged(entity, "Menu/Value") && !ui::textSubmitted(entity, "Menu/Text") &&
                   !ui::itemActivated(entity, "Menu/Items") && !ui::cancelled(entity);
        };
        CHECK(silent(other));
        CHECK(silent(Entity{}));
        CHECK(silent(Entity{ canvases.world.registry(), {} }));
        canvases.world.registry().destroy(canvas);
        CHECK(silent(canvas));
        CHECK(capture.warnings.empty()); // Nor of a wrong path: ui::find's to tell

        canvases.world.update(0.0f);
        CHECK(silent(canvas));
    }

    TEST_CASE("tell each event once in onUpdate and in onFixedUpdate, at any frame rate")
    {
        for (const int updatesPerSecond : { 30, 144 })
        {
            for (const bool readInStep : { false, true })
            {
                CAPTURE(updatesPerSecond);
                CAPTURE(readInStep);
                reflect::TypeRegistry types;
                REQUIRE(scripting::registerScript<ControlReader>(types, "ControlReader"));
                world::World world;
                world.addSystem<scripting::ScriptSystem>();
                auto& registry = world.registry();
                const auto attach = [&](world::Entity entity) -> ControlReader& {
                    auto script = scripting::attachScript(registry, types, entity, "ControlReader");
                    REQUIRE(script);
                    auto& reader = *static_cast<ControlReader*>(*script);
                    reader.readInStep = readInStep;
                    return reader;
                };
                const auto canvas = registry.create("Canvas");
                const auto& reader = attach(canvas);
                const auto& other = attach(registry.create("Other")); // With the same paths

                world.begin();
                const auto run = [&](int updates) {
                    for (int update = 0; update < updates; ++update)
                        world.update(1.0f / static_cast<float>(updatesPerSecond));
                };
                constexpr int rounds{ 7 }; // At other places between two steps
                for (int round = 0; round < rounds; ++round)
                {
                    auto& events = registry.events();
                    events.emit(ControlPressed{ .canvas = canvas, .path = "Menu/A" });
                    events.emit(ControlValueChanged{ .canvas = canvas, .path = "Menu/A", .value = static_cast<float>(round) });
                    events.emit(ControlTextSubmitted{ .canvas = canvas, .path = "Menu/A", .text = std::to_string(round) });
                    events.emit(ControlItemActivated{ .canvas = canvas, .path = "Menu/A", .index = round });
                    events.emit(CanvasCancelled{ .canvas = canvas });
                    run(updatesPerSecond / 10 + 1);
                }

                CHECK(reader.presses == rounds);
                CHECK(reader.cancels == rounds);
                CHECK(reader.values == std::vector{ 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f });
                CHECK(reader.texts == std::vector<std::string>{ "0", "1", "2", "3", "4", "5", "6" });
                CHECK(reader.items == std::vector{ 0, 1, 2, 3, 4, 5, 6 });
                CHECK(reader.others == 0);
                CHECK(other.presses + other.cancels + other.others == 0);
                CHECK(other.values.empty());
                CHECK(other.texts.empty());
                CHECK(other.items.empty());
            }
        }
    }
}

TEST_SUITE("UiCanvasSystem")
{
    TEST_CASE("requests a texture set by ID after the tree was built, in a control of the document and in one added in code")
    {
        Canvases canvases;
        const auto canvas = canvases.add("Menu");
        canvases.world.update(0.0f);

        auto* icon = ui::find<ui::TextureRect>(canvas, "Menu/Icon");
        REQUIRE(icon != nullptr);
        auto& added = icon->parent()->addChild(std::make_unique<ui::TextureRect>());
        for (auto* control : { icon, &added })
        {
            control->setTexture(assets::AssetRef<assets::Texture>{ assets::engine::checker });
            REQUIRE(control->texture().slot() == nullptr);
        }
        canvases.world.update(0.0f);

        REQUIRE(ui::find(canvas, "Menu/Icon") == icon); // Still the same tree
        for (const auto* control : { icon, &added })
        {
            CHECK(control->texture().id() == assets::engine::checker);
            CHECK(control->texture().slot() != nullptr); // A failed one without a device, but requested
        }
    }

    TEST_CASE("warns once about a control's asset of a type without a loader")
    {
        Canvases canvases;
        const auto canvas = canvases.add("Menu");
        canvases.world.update(0.0f);
        auto* menu = ui::find(canvas, "Menu");
        REQUIRE(menu != nullptr);
        auto& speaker = menu->addChild(std::make_unique<Speaker>());
        speaker.voice = assets::AssetRef<Voice>{ assets::AssetId{ 0xbb } };

        const test_support::LogCapture capture;
        canvases.world.update(0.0f);
        canvases.world.update(0.0f);
        CHECK(speaker.voice.slot() == nullptr);
        CHECK(capture.count("no asset loader for the asset type 'Voice'") == 1);
    }
}
