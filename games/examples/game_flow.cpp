// A game's flow, as scenes/flow_menu.scene and scenes/flow_level.scene play it: a main menu, a timed level with a goal
// and a pause menu, and what the game keeps between them and between runs.
#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;
namespace ui = aegis::ui;

namespace examples
{
/// @brief Game state: the last run through the level. RunTimer starts it and counts its time, Goal finishes it.
struct RunState
{
    AEGIS_FIELD(seconds) float seconds{ 0.0f };   // From the player's first move, 0 before it
    AEGIS_FIELD(finished) bool finished{ false }; // It reached the goal: false for a run that was left, and while it lasts
};

/// @brief Player data, `Records.json` beside the save games: what the player achieved in every run of the game
struct Records
{
    AEGIS_FIELD(bestSeconds) float bestSeconds{ 0.0f };        // Of the finished runs, meaningless without one
    AEGIS_FIELD(finishedRuns) std::uint32_t finishedRuns{ 0 }; // Runs that reached the goal
};

static auto timeText(float seconds) -> std::string
{
    return std::format("{:.2f} s", seconds);
}

static void setLabel(aegis::Entity canvas, std::string_view path, std::string text)
{
    if (auto* label = ui::find<ui::Label>(canvas, path))
        label->setText(std::move(text));
}

static void setVisible(aegis::Entity canvas, std::string_view path, bool visible)
{
    if (auto* control = ui::find(canvas, path))
        control->setVisible(visible);
}

/// @brief The main menu, on its canvas. The Button at 'play' loads 'level', the one at 'quit' ends the game. The
///        CheckBoxes at 'fullscreen' and 'vsync' change the player's settings, apply and save them. The Button at
///        'rebind' waits for an input and makes it the first of the input action 'action', in place of the first one of
///        its device (keyboard and mouse, or gamepad): 'items' hides meanwhile and 'prompt' shows, so what the player
///        presses does nothing else, and Escape cancels. The Labels show the action's inputs by name ('inputs'), the
///        last run's time ('lastRun', RunState) and the best one ('best', Records).
class MainMenu : public aegis::Script
{
public:
    AEGIS_FIELD(level) aegis::AssetRef<aegis::Scene> level;
    AEGIS_FIELD(action) std::string action{ "Jump" };
    // Control paths
    AEGIS_FIELD(items) std::string items{ "Menu/Items" };
    AEGIS_FIELD(prompt) std::string prompt{ "Menu/Prompt" };
    AEGIS_FIELD(play) std::string play{ "Menu/Items/Play" };
    AEGIS_FIELD(fullscreen) std::string fullscreen{ "Menu/Items/Fullscreen" };
    AEGIS_FIELD(vsync) std::string vsync{ "Menu/Items/VSync" };
    AEGIS_FIELD(rebind) std::string rebind{ "Menu/Items/Rebind" };
    AEGIS_FIELD(quit) std::string quit{ "Menu/Items/Quit" };
    AEGIS_FIELD(inputs) std::string inputs{ "Menu/Items/Inputs" };
    AEGIS_FIELD(lastRun) std::string lastRun{ "Menu/Items/LastRun" };
    AEGIS_FIELD(best) std::string best{ "Menu/Items/Best" };

    static void describe(auto& type) { type.template needs<aegis::UiCanvas>(); }

    void onCreate() override
    {
        setCursorMode(aegis::CursorMode::Normal); // Whatever the level left it at
    }

    void onUpdate(float) override
    {
        auto* tree = entity().get<aegis::UiCanvas>().tree();
        if (!tree)
            return;
        // The boxes as the settings are: once per tree, since a press changes the box an update before its event is read
        if (std::exchange(m_shownIn, tree) != tree)
            showSettings();
        showResults();
        // The press that opened the prompt was in the update before the one that read its event: it isn't read here
        if (m_waiting)
            return readInput(*tree);

        if (ui::pressed(entity(), play))
            loadScene(level);
        if (ui::pressed(entity(), quit))
            Script::quit(); // 'quit' is the field
        if (ui::pressed(entity(), rebind))
            setWaiting(true);
        if (const auto checked = ui::valueChanged(entity(), fullscreen))
            changeSetting(&aegis::PlayerSettings::fullscreen, *checked != 0.0f);
        if (const auto checked = ui::valueChanged(entity(), vsync))
            changeSetting(&aegis::PlayerSettings::vsync, *checked != 0.0f);
    }

private:
    void changeSetting(bool aegis::PlayerSettings::* setting, bool value) const
    {
        playerData<aegis::PlayerSettings>().*setting = value;
        applyPlayerSettings();
        savePlayerData<aegis::PlayerSettings>();
    }

    void showSettings()
    {
        const auto& settings = playerData<aegis::PlayerSettings>();
        if (auto* box = ui::find<ui::CheckBox>(entity(), fullscreen))
            box->setChecked(settings.fullscreen);
        if (auto* box = ui::find<ui::CheckBox>(entity(), vsync))
            box->setChecked(settings.vsync);
        setWaiting(false);
    }

    void showResults() const
    {
        const auto& run = gameState<RunState>();
        const auto& records = playerData<Records>();
        setLabel(entity(), lastRun, std::format("Last run: {}", run.finished ? timeText(run.seconds) : run.seconds > 0.0f ? "not finished"
                                                                                                                          : "none"));
        setLabel(entity(), best, std::format("Best: {}", records.finishedRuns > 0 ? timeText(records.bestSeconds) : "none"));

        // Read every time: a new binding is in the map from the next frame on
        std::string names;
        if (const auto* sources = input().map().action(action))
        {
            for (const auto& source : *sources)
                names += std::format("{}{}", names.empty() ? "" : ", ", aegis::inputSourceName(source));
        }
        setLabel(entity(), inputs, std::format("{}: {}", action, names.empty() ? "no input" : names));
    }

    // Waits for an input to bind, or shows the menu again
    void setWaiting(bool waiting)
    {
        m_waiting = waiting;
        setVisible(entity(), items, !waiting);
        setVisible(entity(), prompt, waiting);
    }

    void readInput(ui::ControlTree& tree)
    {
        const auto pressed = input().firstPressed();
        if (!pressed)
            return;
        setWaiting(false);
        tree.setFocus(ui::find(entity(), rebind)); // It lost the focus while it was hidden
        if (*pressed == aegis::InputSource{ aegis::Key::Escape })
            return;

        const auto* current = input().map().action(action);
        if (!current)
            return aegis::log::warn("MainMenu can't bind the input action '{}': the project has none", action);
        auto sources = *current;
        const auto onGamepad = [](const aegis::InputSource& source) {
            return std::holds_alternative<aegis::GamepadButton>(source) || std::holds_alternative<aegis::GamepadAxis>(source);
        };
        if (const auto replaced = std::ranges::find(sources, onGamepad(*pressed), onGamepad); replaced != sources.end())
            sources.erase(replaced);
        std::erase(sources, *pressed); // It may be a later one already
        sources.insert(sources.begin(), *pressed);
        setActionBindings(action, std::move(sources));
    }

    const ui::ControlTree* m_shownIn{ nullptr }; // Only compared: the tree the boxes were set in
    bool m_waiting{ false };                     // For the input to bind
};

/// @brief Times the run on a canvas, the level's HUD: from the first step the character 'player' names wants to move in,
///        it counts the world's fixed steps into RunState, until a Goal finishes the run, and shows them in the Label at
///        'label'. The world's own time runs on across a restart, so it doesn't tell when this run began.
class RunTimer : public aegis::Script
{
public:
    AEGIS_FIELD(player) aegis::EntityRef player;        // With a CharacterController
    AEGIS_FIELD(label) std::string label{ "Hud/Time" }; // A control path
    // State, so a restored save game goes on with its RunState
    AEGIS_FIELD(begun, .state = true) bool begun{ false };      // The run began
    AEGIS_FIELD(steps, .state = true) std::uint32_t steps{ 0 }; // Since the first move

    void onCreate() override
    {
        if (!std::exchange(begun, true))
            gameState<RunState>() = {};
    }

    void onFixedUpdate(float stepSeconds) override
    {
        auto& run = gameState<RunState>();
        if (run.finished || (steps == 0 && !moves()))
            return;
        run.seconds = static_cast<float>(++steps) * stepSeconds; // From the count, so it doesn't drift as a sum would
    }

    void onUpdate(float) override
    {
        setLabel(entity(), label, timeText(gameState<RunState>().seconds));
    }

private:
    // Whether the player wants to move
    [[nodiscard]] auto moves() const -> bool
    {
        const auto* controller = find(player).tryGet<aegis::CharacterController>();
        return controller && controller->desiredVelocity != math::Float3{ 0.0f };
    }
};

/// @brief On a sensor: ends the run when the player first touches it. It marks RunState finished, which keeps its time,
///        counts the run and a best time in Records, saves them, and loads the scene 'menu'.
class Goal : public aegis::Script
{
public:
    AEGIS_FIELD(player) aegis::EntityRef player;
    AEGIS_FIELD(menu) aegis::AssetRef<aegis::Scene> menu;
    AEGIS_FIELD(reached, .state = true) bool reached{ false }; // The run ended

    void onUpdate(float) override
    {
        if (reached || !std::ranges::contains(aegis::physics::contactsBegan(entity()), find(player), &aegis::physics::Contact::other))
            return;
        reached = true;

        auto& run = gameState<RunState>();
        run.finished = true;
        auto& records = playerData<Records>();
        if (records.finishedRuns == 0 || run.seconds < records.bestSeconds)
            records.bestSeconds = run.seconds;
        ++records.finishedRuns;
        savePlayerData<Records>();
        loadScene(menu);
    }
};

/// @brief The level's pause menu, on the canvas that shows it (hidden, modal). The input action 'action' shows it and
///        stops the world's time; the Button at 'resume', or Escape, goes on, the one at 'restart' starts the world's
///        scene again, and the one at 'quitToMenu' loads the scene 'menu'.
class LevelMenu : public aegis::Script
{
public:
    AEGIS_FIELD(action) std::string action{ "Pause" };
    AEGIS_FIELD(menu) aegis::AssetRef<aegis::Scene> menu;
    // Control paths
    AEGIS_FIELD(resume) std::string resume{ "Menu/Items/Resume" };
    AEGIS_FIELD(restart) std::string restart{ "Menu/Items/Restart" };
    AEGIS_FIELD(quitToMenu) std::string quitToMenu{ "Menu/Items/QuitToMenu" };

    static void describe(auto& type) { type.template needs<aegis::UiCanvas>(); }

    void onUpdate(float) override
    {
        // A modal canvas keeps every key from scripts, so this sees no Escape while the menu shows
        if (!entity().get<aegis::UiCanvas>().visible)
        {
            if (input().action(action).pressed())
                show(true);
            return;
        }

        if (ui::pressed(entity(), resume) || ui::cancelled(entity()))
            show(false);
        if (ui::pressed(entity(), quitToMenu))
            loadScene(menu); // A scene change brings the time scale back to 1
        if (const auto current = scene(); current && ui::pressed(entity(), restart))
            loadScene(*current);
    }

private:
    void show(bool visible) const
    {
        entity().get<aegis::UiCanvas>().visible = visible;
        setTimeScale(visible ? 0.0f : 1.0f);
        // A world a save game was loaded into has no scene to start again
        setVisible(entity(), restart, scene().has_value());
    }
};

void registerGameFlow(aegis::GameTypes& types)
{
    types.gameState<RunState>("RunState");
    types.playerData<Records>("Records");
    types.script<MainMenu>("MainMenu");
    types.script<RunTimer>("RunTimer");
    types.script<Goal>("Goal");
    types.script<LevelMenu>("LevelMenu");
}
}
