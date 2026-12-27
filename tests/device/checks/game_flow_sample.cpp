module aegis.test;

import std;
import aegis.assets.data;
import aegis.engine;
import aegis.math;
import aegis.platform;
import aegis.scripting;
import aegis.ui;
import aegis.world;

namespace aegis::test
{
namespace
{
// The sample's scenes, and the entities and controls the check reads and presses, by name and by path
constexpr std::string_view menuSceneFile{ "scenes/flow_menu.scene" };
constexpr std::string_view levelSceneFile{ "scenes/flow_level.scene" };
constexpr std::string_view mainMenuName{ "Main Menu" };
constexpr std::string_view levelMenuName{ "Level Menu" };
constexpr std::string_view hudName{ "HUD" };
constexpr std::string_view characterName{ "Character" };
constexpr std::string_view itemsPath{ "Menu/Items" };
constexpr std::string_view promptPath{ "Menu/Prompt" };
constexpr std::string_view lastRunPath{ "Menu/Items/LastRun" };
constexpr std::string_view bestPath{ "Menu/Items/Best" };
constexpr std::string_view inputsPath{ "Menu/Items/Inputs" };
constexpr std::string_view fullscreenPath{ "Menu/Items/Fullscreen" };
constexpr std::string_view vsyncPath{ "Menu/Items/VSync" };
constexpr std::string_view timePath{ "Hud/Time" };
constexpr std::string_view noTime{ "0.00 s" };
constexpr std::string_view projectInputs{ "Jump: Space, GamepadA" };
constexpr std::string_view reboundInputs{ "Jump: Enter, GamepadA" };

// 30 frames per second, two fixed steps each. The runs take about 260 frames and end by a quit, long before this limit.
constexpr int sampleRate{ 30 };
constexpr std::uint32_t sampleFrameLimit{ 1200 };
// The most frames a step may wait for what it expects: the character needs about 30 to the goal
constexpr std::uint32_t stepFrameLimit{ 90 };
// The frames that may follow the click on Quit: the script reads it in the next one, and the one after ends the run
constexpr std::uint32_t quitFrameLimit{ 5 };
// How far a run's time may lie from the steps the check counted, in seconds: the timer may see the first move a step late,
// and its label is rounded
constexpr double timeTolerance{ 1.0 / 60.0 + 0.006 };
// How far the character may stand from its start, in meters: it settles onto the floor
constexpr float startTolerance{ 0.05f };

struct SampleRun
{
    std::vector<std::string> errors;
    std::uint32_t frames{ 0 };
    std::string best; // The menu's label of the best time, as the run left it
};

// Plays the sample's scenes as a player does: clicks go to the canvases (Engine::feedCanvasInput), keys to the headless
// input. A step is polled once per frame, at the safe point before the update, until it is done, so a step that waits
// for a scene, a label or a menu takes the frames that needs; the first error ends the run.
class SampleShell final : public Shell
{
public:
    // 'savedBest': the label an earlier run left (SampleRun::best), for the run that only looks at what it kept; empty for
    // the run that plays
    SampleShell(SampleRun& run, const std::filesystem::path& saves, std::string savedBest) :
        m_run{ run },
        m_saves{ saves }
    {
        if (savedBest.empty())
        {
            finishRun();
            restartAndFinishSlower();
            resumeAndLeave();
            changeSettings();
            rebindJump();
        }
        else
            findKept(std::move(savedBest));
        click(mainMenuName, "Menu/Items/Quit");
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
    {
        m_input = engine.headlessInput();
        for (const auto& [file, id] : { std::pair{ menuSceneFile, &m_menu }, std::pair{ levelSceneFile, &m_level } })
        {
            const auto found = engine.assets().find(file);
            if (!found)
                return std::unexpected{ EngineError{ .code = EngineErrorCode::SceneFailed, .message = std::format("the sample project has no '{}'", file) } };
            *id = *found;
        }
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        ++m_run.frames;
        m_input->beginFrame();
        if (m_next < m_steps.size())
        {
            auto& [what, run] = m_steps[m_next];
            const bool done = run(frame);
            if (!m_run.errors.empty())
                frame.engine.quit(); // The steps after it build on it
            else if (done)
            {
                ++m_next;
                m_waited = 0;
            }
            else if (++m_waited > stepFrameLimit)
                fail(std::format("waited {} frames for {}", stepFrameLimit, what));
        }
        else if (++m_waited > quitFrameLimit)
            fail(std::format("the game still runs {} frames after the click on Quit", quitFrameLimit));
        if (!m_run.errors.empty())
            frame.engine.quit();
        frame.update(frame.world, world::UpdateMode::Play);
    }

    void onShutdown() override
    {
        if (m_next < m_steps.size() && m_run.errors.empty())
            m_run.errors.push_back(std::format("the run ended while it waited for {}", m_steps[m_next].what));
    }

private:
    struct Step
    {
        std::string what; // What it waits for
        std::function<bool(FrameContext& frame)> run;
    };

    // Waits until 'run' returns true
    void until(std::string what, std::function<bool(FrameContext& frame)> run) { m_steps.push_back({ std::move(what), std::move(run) }); }
    // Runs once
    void step(std::function<void(FrameContext& frame)> run)
    {
        until("a step", [run = std::move(run)](FrameContext& frame) {
            run(frame);
            return true;
        });
    }
    void wait(std::uint32_t frames)
    {
        for (std::uint32_t i = 0; i < frames; ++i)
            step([](FrameContext&) {});
    }

    // The first error only: what follows it fails with it
    void fail(std::string message)
    {
        if (m_run.errors.empty())
            m_run.errors.push_back(std::format("{} (step {} of {}, frame {})", message, m_next, m_steps.size(), m_run.frames));
    }
    void check(bool ok, std::string message)
    {
        if (!ok)
            fail(std::move(message));
    }

    void key(platform::Key key, bool down)
    {
        step([this, key, down](FrameContext&) {
            m_input->apply(platform::KeyEvent{ .key = key, .action = down ? platform::KeyAction::Press : platform::KeyAction::Release });
        });
    }
    void tap(platform::Key pressed)
    {
        key(pressed, true);
        key(pressed, false);
    }

    // The control at 'path' on the canvas of the entity 'canvas'; null while there is none
    static auto control(FrameContext& frame, std::string_view canvas, std::string_view path) -> ui::Control*
    {
        auto& registry = frame.world.registry();
        const auto entity = findByName(registry, canvas);
        auto* tree = entity && registry.has<UiCanvas>(entity) ? registry.get<UiCanvas>(entity).tree() : nullptr;
        return tree ? tree->find(path) : nullptr;
    }
    static auto labelText(FrameContext& frame, std::string_view canvas, std::string_view path) -> std::string
    {
        const auto* label = dynamic_cast<const ui::Label*>(control(frame, canvas, path));
        return label ? label->text() : std::string{ "no Label" };
    }
    void checkLabel(FrameContext& frame, std::string_view canvas, std::string_view path, std::string_view expected, std::string_view when)
    {
        const auto text = labelText(frame, canvas, path);
        check(text == expected, std::format("{} '{}' shows '{}', expected '{}'", when, path, text, expected));
    }
    static auto shows(FrameContext& frame, std::string_view canvas, std::string_view path) -> bool
    {
        const auto* found = control(frame, canvas, path);
        return found && found->visible();
    }

    // Clicks the control once the canvas shows it and laid it out
    void click(std::string_view canvas, std::string_view path)
    {
        until(std::format("'{}' to click", path), [this, canvas, path](FrameContext& frame) {
            const auto* found = control(frame, canvas, path);
            if (!found || !found->visible() || found->rect().size.x <= 0.0f)
                return false;
            m_cursor = found->rect().position + found->rect().size * 0.5f;
            frame.engine.feedCanvasInput({ .cursor = m_cursor, .primaryDown = true, .primaryPressed = true });
            return true;
        });
        step([this](FrameContext& frame) { frame.engine.feedCanvasInput({ .cursor = m_cursor, .primaryReleased = true }); });
    }

    static auto holds(FrameContext& frame, assets::AssetId scene) -> bool
    {
        return frame.world.registry().context<scripting::SceneChanges>()->scene(frame.world) == scene;
    }
    void untilScene(assets::AssetId SampleShell::* scene, std::string_view what)
    {
        until(std::string{ what }, [this, scene](FrameContext& frame) { return holds(frame, this->*scene); });
        wait(1); // Its scripts run first in this frame's update
    }

    static auto steps(FrameContext& frame) -> std::uint64_t { return frame.world.registry().time().steps; }

    static auto characterLocation(FrameContext& frame) -> math::Float3
    {
        const auto character = findByName(frame.world.registry(), characterName);
        return character ? frame.world.registry().get<Transform>(character).location : math::Float3{ std::numeric_limits<float>::infinity() };
    }

    // From the menu into the level, where the character stands at its start and no time runs
    void play()
    {
        click(mainMenuName, "Menu/Items/Play");
        untilScene(&SampleShell::m_level, "the level after the click on Play");
        wait(5);
        step([this](FrameContext& frame) {
            m_start = characterLocation(frame);
            checkLabel(frame, hudName, timePath, noTime, "Before the first move");
        });
    }

    // The run's first move: its time counts the steps from here on
    void startWalking()
    {
        step([this](FrameContext& frame) {
            m_begin = steps(frame);
            m_input->apply(platform::KeyEvent{ .key = platform::Key::W, .action = platform::KeyAction::Press });
        });
    }

    // On into the goal, whose script ends the time and asks for the menu in the update before it is there
    void untilGoal()
    {
        until("the menu after the goal", [this](FrameContext& frame) {
            m_end = steps(frame);
            return holds(frame, m_menu);
        });
        key(platform::Key::W, false);
        wait(1);
    }

    // The menu's label of the last run shows the steps from its first move to the goal
    void checkLastRun(FrameContext& frame)
    {
        const auto text = labelText(frame, mainMenuName, lastRunPath);
        const auto counted = static_cast<double>(m_end - m_begin) * static_cast<double>(frame.world.registry().time().fixedStepSeconds);
        double seconds{ 0.0 };
        constexpr std::string_view prefix{ "Last run: " };
        const bool timed = text.starts_with(prefix) && std::from_chars(text.data() + prefix.size(), text.data() + text.size(), seconds).ec == std::errc{};
        check(timed && std::abs(seconds - counted) <= timeTolerance, std::format("After the goal the menu shows '{}', expected about {:.3f} s", text, counted));
        m_seconds = seconds;
    }

    // 'Records.json' has the number of finished runs
    void checkRecords(std::uint32_t finishedRuns)
    {
        std::ifstream stream{ m_saves / "Records.json", std::ios::binary };
        const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        check(text.contains(std::format("\"finishedRuns\": {}", finishedRuns)), std::format("Records.json doesn't hold {} finished runs: '{}'", finishedRuns, text));
    }

    // Play, into the goal, and back in the menu with the time as the last and the best one
    void finishRun()
    {
        wait(1);
        step([this](FrameContext& frame) {
            checkLabel(frame, mainMenuName, lastRunPath, "Last run: none", "At the start");
            checkLabel(frame, mainMenuName, bestPath, "Best: none", "At the start");
        });
        play();
        startWalking();
        untilGoal();
        step([this](FrameContext& frame) {
            checkLastRun(frame);
            m_run.best = std::format("Best: {:.2f} s", m_seconds);
            checkLabel(frame, mainMenuName, bestPath, m_run.best, "After the first run");
            checkRecords(1);
        });
    }

    // Escape opens the level's menu, which stops the time
    void pause()
    {
        tap(platform::Key::Escape);
        step([this](FrameContext& frame) {
            check(levelMenuShows(frame) && frame.world.timeScale() == 0.0f, "Escape didn't open the level's menu, or time runs on under it");
        });
    }
    static auto levelMenuShows(FrameContext& frame) -> bool
    {
        auto& registry = frame.world.registry();
        const auto menu = findByName(registry, levelMenuName);
        return menu && registry.get<UiCanvas>(menu).visible;
    }

    // Restart puts the character and the timer back to their start; the run that follows dawdles, so the first one's time
    // stays the best
    void restartAndFinishSlower()
    {
        play();
        key(platform::Key::W, true);
        wait(10);
        key(platform::Key::W, false);
        pause();
        step([this](FrameContext& frame) {
            check(math::length(characterLocation(frame) - m_start) > 0.5f && labelText(frame, hudName, timePath) != noTime, "The character didn't walk, or its time didn't run");
        });
        click(levelMenuName, "Menu/Items/Restart");
        until("the restart", [this](FrameContext& frame) { return math::length(characterLocation(frame) - m_start) < startTolerance; });
        wait(5);
        step([this](FrameContext& frame) {
            check(math::length(characterLocation(frame) - m_start) < startTolerance, "After the restart the character moves");
            checkLabel(frame, hudName, timePath, noTime, "After the restart");
            check(!levelMenuShows(frame) && frame.world.timeScale() == 1.0f, "After the restart the level's menu still shows, or time stands still");
        });

        startWalking();
        wait(5);
        key(platform::Key::W, false);
        wait(10);
        key(platform::Key::W, true);
        untilGoal();
        step([this](FrameContext& frame) {
            checkLastRun(frame);
            checkLabel(frame, mainMenuName, bestPath, m_run.best, "After a slower run");
            checkRecords(2);
        });
    }

    // Resume lets time run on, and "Quit to menu" leaves a run without a time
    void resumeAndLeave()
    {
        play();
        key(platform::Key::W, true);
        wait(5);
        key(platform::Key::W, false);
        pause();
        click(levelMenuName, "Menu/Items/Resume");
        until("the level to go on", [](FrameContext& frame) { return !levelMenuShows(frame) && frame.world.timeScale() == 1.0f; });
        pause();
        click(levelMenuName, "Menu/Items/QuitToMenu");
        untilScene(&SampleShell::m_menu, "the menu after 'Quit to menu'");
        step([this](FrameContext& frame) {
            checkLabel(frame, mainMenuName, lastRunPath, "Last run: not finished", "After a run that was left");
            checkLabel(frame, mainMenuName, bestPath, m_run.best, "After a run that was left");
            checkRecords(2);
        });
    }

    void checkSettings(FrameContext& frame, bool fullscreen, bool vsync, std::string_view when)
    {
        const auto& settings = *frame.engine.gameState().getPlayerData<PlayerSettings>();
        const auto* fullscreenBox = dynamic_cast<const ui::CheckBox*>(control(frame, mainMenuName, fullscreenPath));
        const auto* vsyncBox = dynamic_cast<const ui::CheckBox*>(control(frame, mainMenuName, vsyncPath));
        check(settings.fullscreen == fullscreen && settings.vsync == vsync, std::format("{} the player's settings are fullscreen = {}, vsync = {}", when, settings.fullscreen, settings.vsync));
        check(fullscreenBox && fullscreenBox->checked() == fullscreen && vsyncBox && vsyncBox->checked() == vsync, std::format("{} the menu's boxes don't show the player's settings", when));
    }

    void changeSettings()
    {
        step([this](FrameContext& frame) { checkSettings(frame, false, true, "At first"); });
        click(mainMenuName, fullscreenPath);
        click(mainMenuName, vsyncPath);
        wait(2);
        step([this](FrameContext& frame) {
            checkSettings(frame, true, false, "After a click on each box");
            check(std::filesystem::exists(m_saves / "PlayerSettings.json"), "The menu didn't save the player's settings");
        });
    }

    // The prompt takes the next key, even the one that presses the button again, but not the one that opened it
    void rebindJump()
    {
        const auto untilPrompt = [this] {
            until("the prompt for a key", [](FrameContext& frame) { return shows(frame, mainMenuName, promptPath) && !shows(frame, mainMenuName, itemsPath); });
        };
        const auto untilItems = [this] {
            until("the menu after the prompt", [](FrameContext& frame) { return !shows(frame, mainMenuName, promptPath) && shows(frame, mainMenuName, itemsPath); });
            wait(3);
        };
        click(mainMenuName, "Menu/Items/Rebind");
        untilPrompt();
        tap(platform::Key::Escape);
        untilItems();
        step([this](FrameContext& frame) { checkLabel(frame, mainMenuName, inputsPath, projectInputs, "After Escape in the prompt"); });
        tap(platform::Key::Enter); // The button has the focus
        untilPrompt();
        wait(3);
        step([this](FrameContext& frame) {
            check(shows(frame, mainMenuName, promptPath), "The key that opened the prompt also answered it");
        });
        tap(platform::Key::Enter);
        untilItems();
        step([this](FrameContext& frame) {
            check(shows(frame, mainMenuName, itemsPath), "The key that was bound also opened the prompt again");
            checkLabel(frame, mainMenuName, inputsPath, reboundInputs, "After Enter in the prompt");
        });
    }

    // What the run before kept, in the menu of a new one
    void findKept(std::string savedBest)
    {
        wait(1);
        step([this, savedBest = std::move(savedBest)](FrameContext& frame) {
            checkLabel(frame, mainMenuName, bestPath, savedBest, "In the next run");
            checkLabel(frame, mainMenuName, lastRunPath, "Last run: none", "In the next run");
            checkLabel(frame, mainMenuName, inputsPath, reboundInputs, "In the next run");
            checkSettings(frame, true, false, "In the next run");
        });
    }

    SampleRun& m_run;
    std::filesystem::path m_saves;
    platform::InputState* m_input{ nullptr };
    std::vector<Step> m_steps;
    std::size_t m_next{ 0 };
    std::uint32_t m_waited{ 0 }; // Frames in the current step
    assets::AssetId m_menu;
    assets::AssetId m_level;
    math::Float2 m_cursor;      // Where the click goes, in the view's pixels
    math::Float3 m_start;       // Where the level puts the character
    std::uint64_t m_begin{ 0 }; // The world's steps before the run's first move, and when the menu was back
    std::uint64_t m_end{ 0 };
    double m_seconds{ 0.0 }; // The last run's, from its label
};

auto playSample(const std::filesystem::path& saves, std::string savedBest) -> SampleRun
{
    SampleRun run;
    const ScenePlay play{ .scene = menuSceneFile, .extent = flowExtent, .rate = sampleRate, .frames = sampleFrameLimit, .saveFolder = saves, .playerSettings = true };
    playExamplesScene(play, [&](Engine&) { return std::make_unique<SampleShell>(run, saves, std::move(savedBest)); }, run.errors);
    if (run.errors.empty() && run.frames >= sampleFrameLimit)
        run.errors.push_back("the run ended by its frame limit, not by the click on Quit");
    return run;
}
}

auto checkFlowSample(const std::filesystem::path& saves) -> std::vector<std::string>
{
    auto first = playSample(saves, {});
    if (!first.errors.empty())
        return first.errors;
    const auto second = playSample(saves, first.best);
    if (second.errors.empty())
        std::println("Flow sample verified in {} and {} frames: '{}' of its first run outlasted a slower one, one that was left and the engine", first.frames, second.frames, first.best);
    return second.errors;
}
}
