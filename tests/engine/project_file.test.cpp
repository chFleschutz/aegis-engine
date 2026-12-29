#include <doctest/doctest.h>

import std;
import aegis.physics;
import aegis.platform;
import aegis.project_file;
import aegis.reflect;
import aegis.serialize;

namespace
{
using namespace aegis;
using platform::AxisBinding;
using platform::AxisPair;
using platform::GamepadAxis;
using platform::GamepadButton;
using platform::InputMap;
using platform::InputSource;
using platform::Key;
using platform::MouseButton;

constexpr std::string_view FULL_FILE = R"({
  // Comments are fine
  "input": {
    "actions": { "Jump": ["Space", "GamepadA"], "Fire": ["MouseLeft", "GamepadRightTrigger"] },
    "axes": { "MoveX": [ { "negative": "A", "positive": "D" }, { "axis": "GamepadLeftX" } ] },
    "deadZone": 0.25
  }
})";

// The error parseProjectFile gives for 'text'; fails the test if it parses.
auto parseError(std::string_view text) -> serialize::Error
{
    auto file = parseProjectFile(text);
    REQUIRE_FALSE(file.has_value());
    return file.error();
}

// 'text', an 'input' object, as readInput reads it; fails the test if it isn't JSON.
auto readBindings(std::string_view text, std::vector<SkippedBindings>* skipped = nullptr) -> std::expected<InputMap, serialize::Error>
{
    const auto node = serialize::parseJson(text);
    REQUIRE(node.has_value());
    return readInput(*node, skipped);
}

// A project's map: "Jump" (Space, GamepadA), "Fire" (MouseLeft) and "MoveY" (S/W, GamepadLeftY inverted).
auto projectMap() -> InputMap
{
    InputMap map;
    REQUIRE(map.addAction("Jump", { Key::Space, GamepadButton::A }));
    REQUIRE(map.addAction("Fire", { MouseButton::Left }));
    REQUIRE(map.addAxis("MoveY", { { .source = AxisPair{ Key::S, Key::W } }, { .source = GamepadAxis::LeftY, .scale = -1.0f } }));
    map.setDeadZone(0.25f);
    return map;
}

class TempFolder
{
public:
    TempFolder()
    {
        static int counter = 0;
        path = std::filesystem::temp_directory_path() / std::format("aegis-project-test-{}-{}", std::chrono::steady_clock::now().time_since_epoch().count(), counter++);
        std::filesystem::create_directories(path);
    }
    TempFolder(const TempFolder&) = delete;
    auto operator=(const TempFolder&) -> TempFolder& = delete;
    ~TempFolder()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    auto write(std::string_view text) const -> void
    {
        std::ofstream{ path / PROJECT_FILE_NAME, std::ios::binary } << text;
    }

    std::filesystem::path path;
};
}

TEST_SUITE("engine::contentPath")
{
    TEST_CASE("spells a path as the asset database does and keeps a folder's slash")
    {
        const auto cases = std::to_array<std::pair<std::string_view, std::string_view>>({
            { "levels/bonus.scene", "levels/bonus.scene" },
            { "levels\\bonus.scene", "levels/bonus.scene" },
            { "./levels/", "levels/" },
            { ".\\levels\\", "levels/" },
            { "././levels//bonus///a.scene", "levels/bonus/a.scene" },
            { "levels/./a.scene", "levels/a.scene" },
            { "levels//", "levels/" },
            { "levels/..a/b..", "levels/..a/b.." },
        });
        for (const auto& [path, expected] : cases)
        {
            CAPTURE(path);
            CHECK(contentPath(path) == std::string{ expected });
        }
    }

    TEST_CASE("is none for a path that names nothing inside the content")
    {
        for (const auto path : { "", ".", "./", "/", "/levels/a.scene", "\\levels", "//server/a", "C:/levels/a.scene", "C:a.scene", "..", "../a.scene", "levels/../../a.scene", "levels\\..\\a.scene" })
        {
            CAPTURE(path);
            CHECK_FALSE(contentPath(path).has_value());
        }
    }
}

TEST_SUITE("engine::parseProjectFile")
{
    TEST_CASE("reads the input actions, axes and dead zone")
    {
        const auto file = parseProjectFile(FULL_FILE);
        REQUIRE(file.has_value());
        const auto& map = file->input;

        REQUIRE(map.action("Jump") != nullptr);
        CHECK(*map.action("Jump") == std::vector<InputSource>{ Key::Space, GamepadButton::A });
        CHECK(*map.action("Fire") == std::vector<InputSource>{ MouseButton::Left, GamepadAxis::RightTrigger });

        const auto* axis = map.axis("MoveX");
        REQUIRE(axis != nullptr);
        REQUIRE(axis->size() == 2);
        const auto& pair = std::get<AxisPair>((*axis)[0].source);
        CHECK(pair.negative == InputSource{ Key::A });
        CHECK(pair.positive == InputSource{ Key::D });
        CHECK((*axis)[0].scale == 1.0f);
        CHECK(std::get<GamepadAxis>((*axis)[1].source) == GamepadAxis::LeftX);
        CHECK((*axis)[1].scale == 1.0f);
        CHECK(map.deadZone() == doctest::Approx(0.25f));
    }

    TEST_CASE("reads the scale of an axis binding, of a gamepad axis and of a pair")
    {
        const auto file = parseProjectFile(R"({ "input": { "axes": { "MoveY": [ { "axis": "GamepadLeftY", "scale": -1 }, { "negative": "S", "positive": "W", "scale": 0.5 } ] } } })");
        REQUIRE(file.has_value());
        const auto* axis = file->input.axis("MoveY");
        REQUIRE(axis != nullptr);
        REQUIRE(axis->size() == 2);
        CHECK(std::get<GamepadAxis>((*axis)[0].source) == GamepadAxis::LeftY);
        CHECK((*axis)[0].scale == -1.0f);
        CHECK(std::holds_alternative<AxisPair>((*axis)[1].source));
        CHECK((*axis)[1].scale == 0.5f);
    }

    TEST_CASE("every key is optional")
    {
        for (const auto text : { "{}", R"({ "input": {} })", R"({ "input": { "actions": {} } })", R"({ "physics": {} })", R"({ "physics": { "layers": [] } })", R"({ "cook": {} })" })
        {
            const auto file = parseProjectFile(text);
            REQUIRE(file.has_value());
            CHECK(file->input.empty());
            CHECK(file->input.deadZone() == platform::InputMap::DEFAULT_DEAD_ZONE);
            CHECK(file->physics == physics::CollisionLayers{});
            CHECK(file->name.empty());
            CHECK(file->version.empty());
            CHECK(file->icon.empty());
            CHECK(file->cookInclude.empty());
            CHECK(file->cookExclude.empty());
        }
    }

    TEST_CASE("reads the name, version and icon")
    {
        const auto file = parseProjectFile(R"({ "name": "Marble Run", "version": "1.2.0-beta", "icon": "ui/icon.png" })");
        REQUIRE(file.has_value());
        CHECK(file->name == "Marble Run");
        CHECK(file->version == "1.2.0-beta");
        CHECK(file->icon == "ui/icon.png");
    }

    TEST_CASE("rejects a name, version or icon that is not a string with its line")
    {
        for (const std::string_view key : { "name", "version", "icon" })
        {
            const auto error = parseError(std::format("{{\n  \"{}\": 1 }}", key));
            CHECK(error.code == serialize::ErrorCode::InvalidData);
            CHECK(error.message.contains(std::format("'{}'", key)));
            CHECK(error.message.contains("a string"));
            CHECK(error.line == 2);
        }
    }

    TEST_CASE("normalises the paths of the icon, cook.include and cook.exclude")
    {
        const auto file = parseProjectFile(R"({ "icon": ".\\ui\\icon.png",
            "cook": { "include": ["./dialogue//", "levels\\bonus.scene"], "exclude": [".\\levels\\test\\", "levels//draft.scene"] } })");
        REQUIRE(file.has_value());
        CHECK(file->icon == "ui/icon.png");
        CHECK(file->cookInclude == std::vector<std::string>{ "dialogue/", "levels/bonus.scene" });
        CHECK(file->cookExclude == std::vector<std::string>{ "levels/test/", "levels/draft.scene" });
    }

    TEST_CASE("rejects an icon outside the content with its line")
    {
        for (const std::string_view path : { "../icon.png", "/ui/icon.png", "C:/icon.png", "./" })
        {
            CAPTURE(path);
            const auto error = parseError(std::format("{{\n  \"icon\": \"{}\" }}", path));
            CHECK(error.code == serialize::ErrorCode::InvalidData);
            CHECK(error.message.contains(std::format("'icon': '{}'", path)));
            CHECK(error.line == 2);
        }
    }

    TEST_CASE("rejects an empty icon path")
    {
        const auto error = parseError(R"({ "icon": "" })");
        CHECK(error.code == serialize::ErrorCode::InvalidData);
        CHECK(error.message.contains("'icon'"));
        // An empty name or version is the same as none
        CHECK(parseProjectFile(R"({ "name": "", "version": "" })").has_value());
    }

    TEST_CASE("rejects text that is not JSON")
    {
        CHECK(parseError(R"({ "input": )").code == serialize::ErrorCode::Syntax);
    }

    TEST_CASE("rejects an unknown input name with its line")
    {
        const auto error = parseError("{ \"input\": {\n  \"actions\": {\n    \"Jump\": [\"Spcae\"] } } }");
        CHECK(error.code == serialize::ErrorCode::InvalidData);
        CHECK(error.message.contains("'Spcae'"));
        CHECK(error.line == 3);
    }

    TEST_CASE("rejects unknown keys")
    {
        CHECK(parseError(R"({ "inptu": {} })").message.contains("'inptu'"));
        CHECK(parseError(R"({ "input": { "action": {} } })").message.contains("'action'"));
        CHECK(parseError(R"({ "input": { "axes": { "X": [ { "axis": "GamepadLeftX", "invert": true } ] } } })").message.contains("'invert'"));
    }

    TEST_CASE("rejects a name taken twice")
    {
        // Twice in one object is a JSON error already; an action and an axis share one set of names.
        CHECK(parseError(R"({ "input": { "actions": { "Jump": [], "Jump": [] } } })").code == serialize::ErrorCode::Syntax);
        const auto error = parseError(R"({ "input": { "actions": { "Move": ["W"] }, "axes": { "Move": [] } } })");
        CHECK(error.code == serialize::ErrorCode::InvalidData);
        CHECK(error.message.contains("'Move'"));
    }

    TEST_CASE("rejects malformed axis bindings")
    {
        CHECK(parseError(R"({ "input": { "axes": { "X": [ { "axis": "Space" } ] } } })").message.contains("no gamepad axis"));
        CHECK(parseError(R"({ "input": { "axes": { "X": [ { "negative": "A" } ] } } })").message.contains("needs"));
        CHECK(parseError(R"({ "input": { "axes": { "X": [ { "axis": "GamepadLeftX", "negative": "A" } ] } } })").message.contains("not both"));
        CHECK(parseError(R"({ "input": { "axes": { "X": [ "GamepadLeftX" ] } } })").message.contains("an object"));
        CHECK(parseError(R"({ "input": { "axes": { "X": [ { "negative": "GamepadLeftX", "positive": "D" } ] } } })").message.contains("not in a pair"));
    }

    TEST_CASE("rejects an axis scale that is 0, not finite or not a number, with its line")
    {
        // The last two are numbers a float can't hold: one is infinite in it, the other 0
        for (const std::string_view scale : { "0", "-0.0", "\"2\"", "true", "null", "1e39", "1e-60" })
        {
            CAPTURE(scale);
            const auto error = parseError(std::format("{{ \"input\": {{ \"axes\": {{ \"X\": [\n  {{ \"axis\": \"GamepadLeftX\",\n    \"scale\": {} }} ] }} }} }}", scale));
            CHECK(error.code == serialize::ErrorCode::InvalidData);
            CHECK(error.message.contains("'scale'"));
            CHECK(error.line == 3);
        }
    }

    TEST_CASE("rejects values of the wrong kind")
    {
        CHECK(parseError(R"([])").code == serialize::ErrorCode::InvalidData);
        CHECK(parseError(R"({ "input": { "actions": { "Jump": "Space" } } })").message.contains("an array"));
        CHECK(parseError(R"({ "input": { "actions": { "Jump": [32] } } })").message.contains("a string"));
    }

    TEST_CASE("rejects a dead zone below 0 or from 1 up")
    {
        CHECK(parseError(R"({ "input": { "deadZone": 1 } })").message.contains("deadZone"));
        CHECK(parseError(R"({ "input": { "deadZone": -0.1 } })").message.contains("deadZone"));
        CHECK(parseError(R"({ "input": { "deadZone": "0.2" } })").message.contains("deadZone"));
    }

    TEST_CASE("reads the collision layers after Default and the pairs they ignore")
    {
        const auto file = parseProjectFile(R"({ "physics": { "layers": ["Player", "Debris"], "ignore": [["Player", "Debris"], ["Default", "Default"]] } })");
        REQUIRE(file.has_value());
        const auto& layers = file->physics;
        REQUIRE(layers.count() == 3);
        CHECK(layers.names()[0] == std::string{ physics::CollisionLayers::DEFAULT_NAME });
        CHECK(layers.index("Player") == 1u);
        CHECK(layers.index("Debris") == 2u);
        CHECK_FALSE(layers.collides(1, 2));
        CHECK_FALSE(layers.collides(0, 0));
        CHECK(layers.collides(1, 1));
        CHECK(layers.collides(0, 2));
    }

    TEST_CASE("rejects an unknown layer name in a pair with its line")
    {
        const auto error = parseError("{ \"physics\": {\n  \"layers\": [\"Player\"],\n  \"ignore\": [\n    [\"Player\", \"Debirs\"] ] } }");
        CHECK(error.code == serialize::ErrorCode::InvalidData);
        CHECK(error.message.contains("'Debirs'"));
        CHECK(error.line == 4);
    }

    TEST_CASE("rejects a layer named twice with its line, Default included")
    {
        const auto error = parseError("{ \"physics\": { \"layers\": [\n  \"Player\",\n  \"Player\"] } }");
        CHECK(error.code == serialize::ErrorCode::InvalidData);
        CHECK(error.message.contains("'Player'"));
        CHECK(error.line == 3);
        const auto listed = parseError("{ \"physics\": {\n  \"layers\": [\"Default\"] } }");
        CHECK(listed.message.contains("'Default'"));
        CHECK(listed.line == 2);
    }

    TEST_CASE("rejects more than 16 layers with the line of the first too many")
    {
        std::string text = "{ \"physics\": { \"layers\": [";
        for (int i = 1; i <= 16; ++i)
            text += std::format("{}\n  \"Layer{}\"", i == 1 ? "" : ",", i);
        text += "] } }";
        const auto error = parseError(text);
        CHECK(error.code == serialize::ErrorCode::InvalidData);
        CHECK(error.message.contains("'Layer16'"));
        CHECK(error.line == 17);

        text = "{ \"physics\": { \"layers\": [";
        for (int i = 1; i <= 15; ++i)
            text += std::format("{}\"Layer{}\"", i == 1 ? "" : ",", i);
        text += "] } }";
        const auto full = parseProjectFile(text);
        REQUIRE(full.has_value());
        CHECK(full->physics.count() == physics::CollisionLayers::MAX_LAYERS);
    }

    TEST_CASE("reads the paths cook.include names, in order")
    {
        const auto file = parseProjectFile(R"({ "cook": { "include": ["dialogue/", "levels/bonus.scene"] } })");
        REQUIRE(file.has_value());
        CHECK(file->cookInclude == std::vector<std::string>{ "dialogue/", "levels/bonus.scene" });
    }

    TEST_CASE("rejects a malformed cook section with its line")
    {
        // Each case's fault is on its second line.
        const auto cases = std::to_array<std::pair<std::string_view, std::string_view>>({
            { "{ \"cook\":\n  [] }", "an object" },
            { "{ \"cook\": {\n  \"includes\": [] } }", "'includes'" },
            { "{ \"cook\": {\n  \"include\": \"ui/\" } }", "an array" },
            { "{ \"cook\": { \"include\": [\n  3] } }", "a string" },
            { "{ \"cook\": { \"include\": [\n  \"\"] } }", "needs a path" },
            { "{ \"cook\": { \"include\": [\n  \"../a.scene\"] } }", "'../a.scene' is no path inside" },
            { "{ \"cook\": { \"include\": [\n  \"C:/a.scene\"] } }", "'C:/a.scene' is no path inside" },
            { "{ \"cook\": {\n  \"exclude\": \"ui/\" } }", "an array" },
            { "{ \"cook\": { \"exclude\": [\n  3] } }", "a string" },
            { "{ \"cook\": { \"exclude\": [\n  \"\"] } }", "needs a path" },
            { "{ \"cook\": { \"exclude\": [\n  \"levels/../../a.scene\"] } }", "a path in 'exclude': 'levels/../../a.scene' is no path inside" },
            { "{ \"cook\": { \"exclude\": [\n  \"/a.scene\"] } }", "'/a.scene' is no path inside" },
        });
        for (const auto& [text, message] : cases)
        {
            CAPTURE(text);
            const auto error = parseError(text);
            CHECK(error.code == serialize::ErrorCode::InvalidData);
            CHECK(error.message.contains(message));
            CHECK(error.line == 2);
        }
    }

    TEST_CASE("rejects a path the cook is to take and to leave out with its line in cook.exclude")
    {
        // Each case's fault is on its second line, however the two spell the path.
        const auto cases = std::to_array<std::pair<std::string_view, std::string_view>>({
            { "{ \"cook\": { \"include\": [\"a.scene\", \"b.scene\"], \"exclude\": [\"c.scene\",\n  \"b.scene\"] } }", "'b.scene' is in both" },
            { "{ \"cook\": { \"exclude\": [\n  \".\\\\levels\"], \"include\": [\"levels/\"] } }", "'levels' is in both" },
            { "{ \"icon\": \"ui/icon.png\", \"cook\": { \"exclude\": [\n  \"./ui/icon.png\"] } }", "the icon 'ui/icon.png'" },
        });
        for (const auto& [text, message] : cases)
        {
            CAPTURE(text);
            const auto error = parseError(text);
            CHECK(error.code == serialize::ErrorCode::InvalidData);
            CHECK(error.message.contains(message));
            CHECK(error.line == 2);
        }
        // A file in an excluded folder is no such path
        CHECK(parseProjectFile(R"({ "icon": "ui/icon.png", "cook": { "include": ["levels/bonus.scene"], "exclude": ["levels/", "ui/"] } })").has_value());
    }

    TEST_CASE("rejects a malformed physics section with its line")
    {
        // Each case's fault is on its second line.
        const auto cases = std::to_array<std::pair<std::string_view, std::string_view>>({
            { "{ \"physics\": {\n  \"layer\": [] } }", "'layer'" },
            { "{ \"physics\": {\n  \"layers\": \"Player\" } }", "an array" },
            { "{ \"physics\": { \"layers\": [\n  \"\"] } }", "needs a name" },
            { "{ \"physics\": { \"layers\": [\n  3] } }", "a string" },
            { "{ \"physics\": { \"layers\": [\"A\"], \"ignore\": [\n  [\"A\"]] } }", "two layers" },
            { "{ \"physics\": { \"layers\": [\"A\"], \"ignore\": [\n  \"A\"] } }", "an array" },
            { "{ \"physics\": { \"ignore\": [[\"Default\",\n  \"\"]] } }", "unknown layer" },
        });
        for (const auto& [text, message] : cases)
        {
            CAPTURE(text);
            const auto error = parseError(text);
            CHECK(error.code == serialize::ErrorCode::InvalidData);
            CHECK(error.message.contains(message));
            CHECK(error.line == 2);
        }
    }
}

TEST_SUITE("engine::cookIncludes")
{
    TEST_CASE("adds the icon after cook.include")
    {
        const auto file = parseProjectFile(R"({ "icon": "ui/icon.png", "cook": { "include": ["dialogue/"] } })");
        REQUIRE(file.has_value());
        CHECK(cookIncludes(*file) == std::vector<std::string>{ "dialogue/", "ui/icon.png" });
    }

    TEST_CASE("takes the icon alone when there is no cook.include")
    {
        const auto file = parseProjectFile(R"({ "icon": "ui/icon.png" })");
        REQUIRE(file.has_value());
        CHECK(cookIncludes(*file) == std::vector<std::string>{ "ui/icon.png" });
    }

    TEST_CASE("lists an icon that cook.include already names once")
    {
        const auto file = parseProjectFile(R"({ "icon": "ui/icon.png", "cook": { "include": ["ui/icon.png", "levels/bonus.scene"] } })");
        REQUIRE(file.has_value());
        CHECK(cookIncludes(*file) == std::vector<std::string>{ "ui/icon.png", "levels/bonus.scene" });
    }

    TEST_CASE("is cook.include alone without an icon")
    {
        const auto file = parseProjectFile(R"({ "cook": { "include": ["dialogue/"] } })");
        REQUIRE(file.has_value());
        CHECK(cookIncludes(*file) == std::vector<std::string>{ "dialogue/" });
        CHECK(cookIncludes(ProjectFile{}).empty());
    }
}

TEST_SUITE("engine::loadProjectFile")
{
    TEST_CASE("a folder without a project file has the default settings")
    {
        const TempFolder folder;
        const auto file = loadProjectFile(folder.path);
        REQUIRE(file.has_value());
        CHECK(file->input.empty());
        CHECK(file->physics.count() == 1);
        CHECK(loadProjectFile({}).has_value());
    }

    TEST_CASE("reads the project file of the folder")
    {
        const TempFolder folder;
        folder.write(FULL_FILE);
        const auto file = loadProjectFile(folder.path);
        REQUIRE(file.has_value());
        CHECK(file->input.action("Jump") != nullptr);
    }

    TEST_CASE("names the file and the line of an error")
    {
        const TempFolder folder;
        folder.write("{\n  \"input\": 3\n}");
        const auto file = loadProjectFile(folder.path);
        REQUIRE_FALSE(file.has_value());
        CHECK(file.error().contains("project.aegis"));
        CHECK(file.error().contains("line 2"));
    }

    TEST_CASE("names a project file that cannot be opened by its path as it was given")
    {
        const TempFolder folder;
        const auto path = folder.path / PROJECT_FILE_NAME;
        std::filesystem::create_directory(path); // A folder where the file should be: it exists and is no file to open

        const auto file = loadProjectFile(folder.path);
        REQUIRE_FALSE(file.has_value());
        CHECK(file.error() == std::format("'{}': cannot open it", path.string()));
    }
}

TEST_SUITE("writeInputBindings")
{
    TEST_CASE("written bindings read back the same")
    {
        auto map = projectMap();
        REQUIRE(map.addAction("Dash", {}));
        REQUIRE(map.addAxis("Zoom", { { .source = AxisPair{ MouseButton::Button4, GamepadButton::DpadUp }, .scale = 0.1f }, { .source = GamepadAxis::RightTrigger, .scale = 1.0e-20f } }));
        const auto text = writeInputBindings(map);
        REQUIRE(text.has_value());
        const auto read = readBindings(*text);
        REQUIRE(read.has_value());

        CHECK(std::ranges::equal(read->actionNames(), map.actionNames()));
        for (const auto& name : map.actionNames())
        {
            CAPTURE(name);
            CHECK(*read->action(name) == *map.action(name));
        }
        CHECK(std::ranges::equal(read->axisNames(), map.axisNames()));
        for (const auto& name : map.axisNames())
        {
            CAPTURE(name);
            CHECK(*read->axis(name) == *map.axis(name));
        }
        CHECK(read->deadZone() == map.deadZone());
    }

    TEST_CASE("leaves out the default scale and dead zone")
    {
        InputMap map;
        CHECK(writeInputBindings(map) == "{}\n");
        REQUIRE(map.addAction("Jump", { Key::J, MouseButton::Left }));
        REQUIRE(map.addAxis("MoveY", { { .source = AxisPair{ Key::S, Key::W } }, { .source = GamepadAxis::LeftY, .scale = -1.0f } }));
        CHECK(writeInputBindings(map) == R"({
  "actions": {
    "Jump": ["J", "MouseLeft"]
  },
  "axes": {
    "MoveY": [
      {
        "negative": "S",
        "positive": "W"
      },
      {
        "axis": "GamepadLeftY",
        "scale": -1
      }
    ]
  }
}
)");
    }

    TEST_CASE("refuses what doesn't read back, naming the action or axis")
    {
        const auto refused = [](const InputMap& map) {
            const auto text = writeInputBindings(map);
            REQUIRE_FALSE(text.has_value());
            CHECK(text.error().code == serialize::ErrorCode::InvalidValue);
            return text.error().message;
        };
        InputMap action;
        REQUIRE(action.addAction("Jump", { Key::Unknown }));
        CHECK(refused(action).contains("'Jump'"));
        InputMap deadZone;
        deadZone.setDeadZone(1.0f);
        CHECK(refused(deadZone).contains("dead zone"));
        for (const auto& binding : { AxisBinding{ .source = AxisPair{ Key::A, GamepadAxis::LeftX } }, AxisBinding{ .source = AxisPair{ Key::Unknown, Key::D } },
                 AxisBinding{ .source = GamepadAxis::LeftX, .scale = 0.0f }, AxisBinding{ .source = GamepadAxis::LeftX, .scale = std::numeric_limits<float>::infinity() } })
        {
            InputMap axis;
            REQUIRE(axis.addAxis("MoveX", { binding }));
            CHECK(refused(axis).contains("'MoveX'"));
        }
    }
}

TEST_SUITE("readInput")
{
    constexpr std::string_view UNKNOWN_INPUTS = R"({
  "actions": {
    "Jump": ["J", "HoloPad"],
    "Fire": ["F"]
  },
  "axes": {
    "MoveX": [ { "axis": "GamepadLeftX" }, { "negative": "A", "positive": "HoloStick" } ],
    "MoveY": [ { "axis": "GamepadLeftY" } ]
  }
})";

    TEST_CASE("leaves out an action or axis with an unknown input when asked to and reports it")
    {
        std::vector<SkippedBindings> skipped;
        const auto map = readBindings(UNKNOWN_INPUTS, &skipped);
        REQUIRE(map.has_value());
        CHECK(std::ranges::equal(map->actionNames(), std::vector<std::string>{ "Fire" }));
        CHECK(std::ranges::equal(map->axisNames(), std::vector<std::string>{ "MoveY" }));
        CHECK(skipped == std::vector<SkippedBindings>{ { .name = "Jump", .reason = "unknown input 'HoloPad'", .line = 3 }, { .name = "MoveX", .reason = "unknown input 'HoloStick'", .line = 7 } });
    }

    TEST_CASE("fails for an unknown input otherwise, with its line")
    {
        const auto map = readBindings(UNKNOWN_INPUTS);
        REQUIRE_FALSE(map.has_value());
        CHECK(map.error().line == 3);
    }

    TEST_CASE("fails for JSON of the wrong shape also when it leaves out unknown inputs")
    {
        std::vector<SkippedBindings> skipped;
        for (const auto text : { "[]", R"({ "actions": [] })", R"({ "actions": { "Jump": "J" } })", R"({ "actions": { "Jump": "HoloPad" } })",
                 R"({ "axes": { "MoveX": [ "HoloStick" ] } })", R"({ "axes": { "MoveX": [ { "axis": "GamepadLeftX", "scale": "2" } ] } })",
                 R"({ "keys": {} })", R"({ "axes": { "MoveX": [ { "negative": "A" } ] } })" })
        {
            CAPTURE(text);
            CHECK_FALSE(readBindings(text, &skipped).has_value());
        }
        CHECK(skipped.empty());
    }
}

TEST_SUITE("layInputBindings")
{
    TEST_CASE("replaces what the bindings have and leaves the rest of the map")
    {
        InputMap bindings;
        REQUIRE(bindings.addAction("Jump", { Key::J }));
        REQUIRE(bindings.addAxis("MoveY", { { .source = GamepadAxis::RightY, .scale = -1.0f } }));
        auto map = projectMap();
        CHECK(layInputBindings(map, bindings).empty());
        CHECK(*map.action("Jump") == std::vector<InputSource>{ Key::J });
        CHECK(*map.action("Fire") == *projectMap().action("Fire"));
        CHECK(*map.axis("MoveY") == std::vector<AxisBinding>{ { .source = GamepadAxis::RightY, .scale = -1.0f } });
        CHECK(map.deadZone() == 0.25f);
    }

    TEST_CASE("skips a name the map doesn't have and reports it")
    {
        InputMap bindings;
        REQUIRE(bindings.addAction("Dash", { Key::J }));
        REQUIRE(bindings.addAction("Jump", { Key::J }));
        REQUIRE(bindings.addAxis("Fire", { { .source = GamepadAxis::LeftX } })); // An action in the project
        auto map = projectMap();
        const auto skipped = layInputBindings(map, bindings);
        REQUIRE(skipped.size() == 2);
        CHECK(skipped[0].name == "Dash");
        CHECK(skipped[0].reason.contains("no action"));
        CHECK(skipped[1].name == "Fire");
        CHECK(skipped[1].reason.contains("no axis"));
        CHECK(*map.action("Jump") == std::vector<InputSource>{ Key::J });
        CHECK(map.action("Dash") == nullptr);
        CHECK(*map.action("Fire") == std::vector<InputSource>{ MouseButton::Left });
    }
}

TEST_SUITE("changedInputBindings")
{
    TEST_CASE("has only the actions and axes whose bindings differ from the project's")
    {
        auto map = projectMap();
        CHECK(changedInputBindings(map, projectMap()).empty());
        REQUIRE(map.setAction("Jump", { Key::J }));
        REQUIRE(map.setAxis("MoveY", { { .source = AxisPair{ Key::S, Key::W } }, { .source = GamepadAxis::LeftY } })); // Its scale alone
        const auto changed = changedInputBindings(map, projectMap());
        CHECK(std::ranges::equal(changed.actionNames(), std::vector<std::string>{ "Jump" }));
        CHECK(*changed.action("Jump") == std::vector<InputSource>{ Key::J });
        CHECK(*changed.axis("MoveY") == *map.axis("MoveY"));
        CHECK(changed.deadZone() == InputMap::DEFAULT_DEAD_ZONE);

        REQUIRE(map.setAction("Jump", *projectMap().action("Jump")));
        CHECK(changedInputBindings(map, projectMap()).actionNames().empty());
    }
}
