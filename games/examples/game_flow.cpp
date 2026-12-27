// A game's flow, as scenes/flow_menu.scene and scenes/flow_level.scene play it: a main menu, a timed level with a goal
// and a pause menu, and what the game keeps between them and between runs.
import std;
import aegis.game;
import aegis.platform;  // The inputs of an action, which aegis.game doesn't name
import aegis.serialize; // The scenes the scripts load are scene assets

namespace math = aegis::math;
namespace platform = aegis::platform;
namespace ui = aegis::ui;

namespace examples
{
/// @brief Game state: the last run through the level. RunTimer starts it and counts its time, Goal finishes it.
struct RunState
{
    float seconds{ 0.0f };  // From the player's first move, 0 before it
    bool finished{ false }; // It reached the goal: false for a run that was left, and while it lasts
};

/// @brief Player data, `Records.json` beside the save games: what the player achieved in every run of the game
struct Records
{
    float bestSeconds{ 0.0f };       // Of the finished runs, meaningless without one
    std::uint32_t finishedRuns{ 0 }; // Runs that reached the goal
};
}

namespace
{
using SceneRef = aegis::assets::AssetRef<aegis::serialize::Scene>;

auto timeText(float seconds) -> std::string
{
    return std::format("{:.2f} s", seconds);
}

// This frame's control tree of the script's entity, or null without one
auto canvasTree(aegis::scripting::ScriptContext& context) -> ui::ControlTree*
{
    return context.has<aegis::UiCanvas>() ? context.get<aegis::UiCanvas>().tree() : nullptr;
}

void setLabel(ui::ControlTree& tree, std::string_view path, std::string text)
{
    if (auto* label = tree.find<ui::Label>(path); label && label->text() != text)
        label->setText(std::move(text));
}

void setVisible(ui::ControlTree& tree, std::string_view path, bool visible)
{
    if (auto* control = tree.find(path))
        control->setVisible(visible);
}

/// @brief The main menu, on its canvas. The Button at 'play' loads 'level', the one at 'quit' ends the game. The
///        CheckBoxes at 'fullscreen' and 'vsync' change the player's settings, apply and save them. The Button at
///        'rebind' waits for an input and makes it the first of the input action 'action', in place of the first one of
///        its device (keyboard and mouse, or gamepad): 'items' hides meanwhile and 'prompt' shows, so what the player
///        presses does nothing else, and Escape cancels. The Labels show the action's inputs by name ('inputs'), the
///        last run's time ('lastRun', RunState) and the best one ('best', Records).
class MainMenu : public aegis::scripting::Script
{
public:
    SceneRef level;                    // A registered field
    std::string action{ "Jump" };      // A registered field
    std::string items{ "Menu/Items" }; // This and the rest are control paths, registered fields
    std::string prompt{ "Menu/Prompt" };
    std::string play{ "Menu/Items/Play" };
    std::string fullscreen{ "Menu/Items/Fullscreen" };
    std::string vsync{ "Menu/Items/VSync" };
    std::string rebind{ "Menu/Items/Rebind" };
    std::string quit{ "Menu/Items/Quit" };
    std::string inputs{ "Menu/Items/Inputs" };
    std::string lastRun{ "Menu/Items/LastRun" };
    std::string best{ "Menu/Items/Best" };

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!context.has<aegis::UiCanvas>())
            aegis::log::warn("MainMenu on '{}' has no UiCanvas to show", context.get<aegis::Name>().name);
        context.setCursorMode(platform::CursorMode::Normal); // Whatever the level left it at
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        auto* tree = canvasTree(context);
        if (!tree)
            return;
        showSettings(context, *tree);
        showResults(context, *tree);
        // The press that opened the prompt was in the update before the one that read its event: it isn't read here
        if (m_waiting)
            return readInput(context, *tree);

        for (const auto& pressed : context.events<aegis::ControlPressed>())
        {
            if (pressed.canvas != context.entity())
                continue;
            if (pressed.path == play)
                context.loadScene(level);
            else if (pressed.path == quit)
                context.quit();
            else if (pressed.path == rebind)
                setWaiting(*tree, true);
        }
        for (const auto& changed : context.events<aegis::ControlValueChanged>())
        {
            if (changed.canvas != context.entity() || (changed.path != fullscreen && changed.path != vsync))
                continue;
            auto& settings = context.playerData<aegis::PlayerSettings>();
            (changed.path == fullscreen ? settings.fullscreen : settings.vsync) = changed.value != 0.0f;
            context.applyPlayerSettings();
            context.savePlayerData<aegis::PlayerSettings>();
        }
    }

private:
    // The boxes as the settings are: once per tree, since a press changes the box an update before its event is read
    void showSettings(aegis::scripting::ScriptContext& context, ui::ControlTree& tree)
    {
        if (std::exchange(m_shownIn, &tree) == &tree)
            return;
        const auto& settings = context.playerData<aegis::PlayerSettings>();
        if (auto* box = tree.find<ui::CheckBox>(fullscreen))
            box->setChecked(settings.fullscreen);
        if (auto* box = tree.find<ui::CheckBox>(vsync))
            box->setChecked(settings.vsync);
        setWaiting(tree, false);
    }

    void showResults(aegis::scripting::ScriptContext& context, ui::ControlTree& tree) const
    {
        const auto& run = context.gameState<examples::RunState>();
        const auto& records = context.playerData<examples::Records>();
        setLabel(tree, lastRun, std::format("Last run: {}", run.finished ? timeText(run.seconds) : run.seconds > 0.0f ? "not finished"
                                                                                                                      : "none"));
        setLabel(tree, best, std::format("Best: {}", records.finishedRuns > 0 ? timeText(records.bestSeconds) : "none"));

        // Read every time: a new binding is in the map from the next frame on
        std::string names;
        if (const auto* sources = context.input().map().action(action))
        {
            for (const auto& source : *sources)
                names += std::format("{}{}", names.empty() ? "" : ", ", platform::inputSourceName(source));
        }
        setLabel(tree, inputs, std::format("{}: {}", action, names.empty() ? "no input" : names));
    }

    // Waits for an input to bind, or shows the menu again
    void setWaiting(ui::ControlTree& tree, bool waiting)
    {
        m_waiting = waiting;
        setVisible(tree, items, !waiting);
        setVisible(tree, prompt, waiting);
    }

    void readInput(aegis::scripting::ScriptContext& context, ui::ControlTree& tree)
    {
        const auto pressed = context.input().firstPressed();
        if (!pressed)
            return;
        setWaiting(tree, false);
        tree.setFocus(tree.find(rebind)); // It lost the focus while it was hidden
        if (*pressed == platform::InputSource{ platform::Key::Escape })
            return;

        const auto* current = context.input().map().action(action);
        if (!current)
            return aegis::log::warn("MainMenu can't bind the input action '{}': the project has none", action);
        auto sources = *current;
        const auto onGamepad = [](const platform::InputSource& source) {
            return std::holds_alternative<platform::GamepadButton>(source) || std::holds_alternative<platform::GamepadAxis>(source);
        };
        if (const auto replaced = std::ranges::find(sources, onGamepad(*pressed), onGamepad); replaced != sources.end())
            sources.erase(replaced);
        std::erase(sources, *pressed); // It may be a later one already
        sources.insert(sources.begin(), *pressed);
        context.setActionBindings(action, std::move(sources));
    }

    const ui::ControlTree* m_shownIn{ nullptr }; // Only compared: the tree the boxes were set in
    bool m_waiting{ false };                     // For the input to bind
};

/// @brief Times the run on a canvas, the level's HUD: from the first step the character 'player' names wants to move in,
///        it counts the world's fixed steps into RunState, until a Goal finishes the run, and shows them in the Label at
///        'label'. The world's own time runs on across a restart, so it doesn't tell when this run began.
class RunTimer : public aegis::scripting::Script
{
public:
    aegis::EntityRef player;         // With a CharacterController, a registered field
    std::string label{ "Hud/Time" }; // A control path, a registered field
    bool begun{ false };             // The run began: a state field, so a restored save game goes on with its RunState
    std::uint32_t steps{ 0 };        // Since the first move, a state field

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!std::exchange(begun, true))
            context.gameState<examples::RunState>() = {};
    }

    void onFixedUpdate(aegis::scripting::ScriptContext& context, float stepSeconds) override
    {
        auto& run = context.gameState<examples::RunState>();
        if (run.finished || (steps == 0 && !moves(context)))
            return;
        run.seconds = static_cast<float>(++steps) * stepSeconds; // From the count, so it doesn't drift as a sum would
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (auto* tree = canvasTree(context))
            setLabel(*tree, label, timeText(context.gameState<examples::RunState>().seconds));
    }

private:
    [[nodiscard]] auto moves(aegis::scripting::ScriptContext& context) const -> bool
    {
        const auto entity = context.find(player);
        const auto& registry = context.registry();
        return entity && registry.has<aegis::physics::CharacterController>(entity) &&
               registry.get<aegis::physics::CharacterController>(entity).desiredVelocity != math::Float3{ 0.0f };
    }
};

/// @brief On a sensor: ends the run when the player first touches it. It marks RunState finished, which keeps its time,
///        counts the run and a best time in Records, saves them, and loads the scene 'menu'.
class Goal : public aegis::scripting::Script
{
public:
    aegis::EntityRef player; // A registered field
    SceneRef menu;           // A registered field
    bool reached{ false };   // The run ended: a state field

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        const auto entity = context.find(player);
        // A contact's 'a' is the entity with the lower ID, so the player may be either
        const auto touched = entity && std::ranges::any_of(context.events<aegis::physics::ContactBegin>(), [&](const auto& contact) {
            return (contact.a == context.entity() && contact.b == entity) || (contact.a == entity && contact.b == context.entity());
        });
        if (reached || !touched)
            return;
        reached = true;

        auto& run = context.gameState<examples::RunState>();
        run.finished = true;
        auto& records = context.playerData<examples::Records>();
        if (records.finishedRuns == 0 || run.seconds < records.bestSeconds)
            records.bestSeconds = run.seconds;
        ++records.finishedRuns;
        context.savePlayerData<examples::Records>();
        context.loadScene(menu);
    }
};

/// @brief The level's pause menu, on the canvas that shows it (hidden, modal). The input action 'action' shows it and
///        stops the world's time; the Button at 'resume', or Escape, goes on, the one at 'restart' starts the world's
///        scene again, and the one at 'quitToMenu' loads the scene 'menu'.
class LevelMenu : public aegis::scripting::Script
{
public:
    std::string action{ "Pause" };                     // A registered field
    SceneRef menu;                                     // A registered field
    std::string resume{ "Menu/Items/Resume" };         // A control path, a registered field
    std::string restart{ "Menu/Items/Restart" };       // A control path, a registered field
    std::string quitToMenu{ "Menu/Items/QuitToMenu" }; // A control path, a registered field

    void onCreate(aegis::scripting::ScriptContext& context) override
    {
        if (!context.has<aegis::UiCanvas>())
            aegis::log::warn("LevelMenu on '{}' has no UiCanvas to show", context.get<aegis::Name>().name);
    }

    void onUpdate(aegis::scripting::ScriptContext& context, float) override
    {
        if (!context.has<aegis::UiCanvas>())
            return;
        auto& canvas = context.get<aegis::UiCanvas>();
        // A modal canvas keeps every key from scripts, so this sees no Escape while the menu shows
        if (!canvas.visible)
        {
            if (context.input().action(action).pressed())
                show(context, canvas, true);
            return;
        }

        for (const auto& pressed : context.events<aegis::ControlPressed>())
        {
            if (pressed.canvas != context.entity())
                continue;
            if (pressed.path == resume)
                show(context, canvas, false);
            else if (pressed.path == quitToMenu)
                context.loadScene(menu); // A scene change brings the time scale back to 1
            else if (const auto scene = context.scene(); scene && pressed.path == restart)
                context.loadScene(*scene);
        }
        for (const auto& cancelled : context.events<aegis::CanvasCancelled>())
        {
            if (cancelled.canvas == context.entity())
                show(context, canvas, false);
        }
    }

private:
    void show(aegis::scripting::ScriptContext& context, aegis::UiCanvas& canvas, bool visible) const
    {
        canvas.visible = visible;
        context.setTimeScale(visible ? 0.0f : 1.0f);
        // A world a save game was loaded into has no scene to start again
        if (auto* tree = canvas.tree())
            setVisible(*tree, restart, context.scene().has_value());
    }
};
}

namespace examples
{
auto registerGameFlow(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerGameState<RunState>(types, "RunState")
        .and_then([](auto builder) { return builder.field("seconds", &RunState::seconds).field("finished", &RunState::finished).status(); })
        .and_then([&types] { return aegis::scripting::registerPlayerData<Records>(types, "Records"); })
        .and_then([](auto builder) { return builder.field("bestSeconds", &Records::bestSeconds).field("finishedRuns", &Records::finishedRuns).status(); })
        .and_then([&types] { return aegis::scripting::registerScript<MainMenu>(types, "MainMenu"); })
        .and_then([](auto builder) {
            return builder.field("level", &MainMenu::level)
                .field("action", &MainMenu::action)
                .field("items", &MainMenu::items)
                .field("prompt", &MainMenu::prompt)
                .field("play", &MainMenu::play)
                .field("fullscreen", &MainMenu::fullscreen)
                .field("vsync", &MainMenu::vsync)
                .field("rebind", &MainMenu::rebind)
                .field("quit", &MainMenu::quit)
                .field("inputs", &MainMenu::inputs)
                .field("lastRun", &MainMenu::lastRun)
                .field("best", &MainMenu::best)
                .status();
        })
        .and_then([&types] { return aegis::scripting::registerScript<RunTimer>(types, "RunTimer"); })
        .and_then([](auto builder) {
            return builder.field("player", &RunTimer::player)
                .field("label", &RunTimer::label)
                .field("begun", &RunTimer::begun)
                .state()
                .field("steps", &RunTimer::steps)
                .state()
                .status();
        })
        .and_then([&types] { return aegis::scripting::registerScript<Goal>(types, "Goal"); })
        .and_then([](auto builder) { return builder.field("player", &Goal::player).field("menu", &Goal::menu).field("reached", &Goal::reached).state().status(); })
        .and_then([&types] { return aegis::scripting::registerScript<LevelMenu>(types, "LevelMenu"); })
        .and_then([](auto builder) {
            return builder.field("action", &LevelMenu::action)
                .field("menu", &LevelMenu::menu)
                .field("resume", &LevelMenu::resume)
                .field("restart", &LevelMenu::restart)
                .field("quitToMenu", &LevelMenu::quitToMenu)
                .status();
        });
}
}
