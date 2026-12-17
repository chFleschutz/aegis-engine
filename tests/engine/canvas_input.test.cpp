#include <doctest/doctest.h>

import std;
import aegis.engine;
import aegis.math;
import aegis.platform;
import aegis.render_passes;
import aegis.rhi;
import aegis.ui;
import aegis.world;

// How the engine routes a frame of input to stacked canvases (routeCanvasInput), and what it keeps from the game.

namespace
{
using namespace aegis;

constexpr math::Float2 viewSize{ 800.0f, 600.0f };

auto entity(std::uint32_t value) -> world::Entity
{
    return world::Entity{ static_cast<entt::entity>(value) };
}

// A tree whose UI units are pixels, laid out at 'size'
auto makeTree() -> ui::ControlTree
{
    return ui::ControlTree{ ui::ScaleSettings{ .mode = ui::ScaleMode::Dpi } };
}

// A Button named 'name' below 'parent', at (x, y) with a size of 100x40, with the control ID 'id'
auto addButton(ui::Control& parent, std::string name, std::uint64_t id, float x, float y) -> ui::Button&
{
    auto& button = parent.emplaceChild<ui::Button>(name);
    button.setName(std::move(name));
    button.setId(ui::ControlId{ id });
    button.setOffsets({ x, y, x + 100.0f, y + 40.0f });
    return button;
}

auto move(float x, float y) -> ui::InputFrame
{
    return { .cursor = math::Float2{ x, y } };
}

auto keys(ui::InputKey pressed) -> ui::InputFrame
{
    return { .keysPressed = pressed };
}

// Presses and releases the primary button at (x, y), returning the release's result after the press's events
auto click(std::span<const CanvasInputTarget> canvases, float x, float y) -> CanvasInputResult
{
    auto pressed = routeCanvasInput(canvases, { .cursor = math::Float2{ x, y }, .primaryDown = true, .primaryPressed = true }, viewSize);
    auto released = routeCanvasInput(canvases, { .cursor = math::Float2{ x, y }, .primaryReleased = true }, viewSize);
    pressed.events.insert(pressed.events.end(), released.events.begin(), released.events.end());
    released.events = std::move(pressed.events);
    return released;
}

// The paths of the ControlPressed events of 'result', each with its canvas
auto presses(const CanvasInputResult& result) -> std::vector<std::pair<world::Entity, std::string>>
{
    std::vector<std::pair<world::Entity, std::string>> found;
    for (const auto& event : result.events)
    {
        if (const auto* pressed = std::get_if<ControlPressed>(&event))
            found.emplace_back(pressed->canvas, pressed->path);
    }
    return found;
}
}

TEST_SUITE("engine canvas input")
{
    TEST_CASE("the top canvas takes the pointer from the canvases below it")
    {
        auto hud = makeTree();
        auto& hudButton = addButton(hud.root(), "Hud", 2, 10.0f, 10.0f);
        hud.layout(viewSize);
        auto below = makeTree();
        auto& belowButton = addButton(below.root(), "Below", 3, 10.0f, 10.0f);
        auto& beside = addButton(below.root(), "Beside", 4, 300.0f, 10.0f);
        below.layout(viewSize);
        // In any order: the sort order decides
        const std::array canvases{
            CanvasInputTarget{ .entity = entity(1), .tree = &below, .sortOrder = 0 },
            CanvasInputTarget{ .entity = entity(2), .tree = &hud, .sortOrder = 5 },
        };

        const auto over = routeCanvasInput(canvases, move(50.0f, 30.0f), viewSize);
        CHECK(over.pointerConsumed);
        CHECK(hudButton.isHovered());
        CHECK_FALSE(belowButton.isHovered());
        CHECK(presses(click(canvases, 50.0f, 30.0f)) == std::vector{ std::pair{ entity(2), std::string{ "Hud" } } });

        // Where the top canvas has nothing, the pointer passes to the canvas below
        CHECK(presses(click(canvases, 350.0f, 30.0f)) == std::vector{ std::pair{ entity(1), std::string{ "Beside" } } });
        CHECK(beside.isHovered());
        CHECK_FALSE(routeCanvasInput(canvases, move(700.0f, 500.0f), viewSize).pointerConsumed);
    }

    TEST_CASE("of canvases with one sort order the later entity is on top")
    {
        auto first = makeTree();
        addButton(first.root(), "First", 2, 10.0f, 10.0f);
        first.layout(viewSize);
        auto second = makeTree();
        addButton(second.root(), "Second", 3, 10.0f, 10.0f);
        second.layout(viewSize);
        const std::array canvases{
            CanvasInputTarget{ .entity = entity(7), .tree = &second },
            CanvasInputTarget{ .entity = entity(3), .tree = &first },
        };
        CHECK(presses(click(canvases, 50.0f, 30.0f)) == std::vector{ std::pair{ entity(7), std::string{ "Second" } } });
    }

    TEST_CASE("a modal canvas below a HUD still takes the keyboard")
    {
        // A HUD shows, and has nothing to focus; its score takes the pointer over the menu's button
        auto hud = makeTree();
        auto& score = hud.root().emplaceChild<ui::Label>("0");
        score.setOffsets({ 220.0f, 220.0f, 320.0f, 240.0f }); // The top half of the menu's button
        score.setMouseFilter(ui::MouseFilter::Stop);
        hud.layout(viewSize);
        auto menu = makeTree();
        auto& panel = menu.root().emplaceChild<ui::Box>();
        panel.setName("Panel");
        panel.setOffsets({ 200.0f, 200.0f, 600.0f, 400.0f });
        auto& resume = addButton(panel, "Resume", 3, 20.0f, 20.0f);
        menu.setModal(true);
        menu.layout(viewSize);
        const std::array canvases{
            CanvasInputTarget{ .entity = entity(1), .tree = &hud, .sortOrder = 10 },
            CanvasInputTarget{ .entity = entity(2), .tree = &menu, .sortOrder = 0 },
        };

        // The HUD has no focus, so the keys pass it
        const auto tabbed = routeCanvasInput(canvases, keys(ui::InputKey::Tab), viewSize);
        CHECK(tabbed.keyboardConsumed);
        CHECK(tabbed.pointerConsumed); // Modal: everywhere
        REQUIRE(menu.focused() == &resume);
        CHECK(hud.focused() == nullptr);
        CHECK(presses(routeCanvasInput(canvases, keys(ui::InputKey::Enter), viewSize)) == std::vector{ std::pair{ entity(2), std::string{ "Panel/Resume" } } });

        const auto cancelled = routeCanvasInput(canvases, keys(ui::InputKey::Escape), viewSize);
        REQUIRE(cancelled.events.size() == 1);
        const auto* cancel = std::get_if<CanvasCancelled>(&cancelled.events.front());
        REQUIRE(cancel != nullptr);
        CHECK(cancel->canvas == entity(2));

        // The HUD's score above the menu's button still takes the pointer from it
        CHECK(presses(click(canvases, 250.0f, 230.0f)).empty());
        CHECK_FALSE(resume.isHovered());
        CHECK(presses(click(canvases, 250.0f, 250.0f)) == std::vector{ std::pair{ entity(2), std::string{ "Panel/Resume" } } });
    }

    TEST_CASE("a canvas that holds the focus takes the keys from the canvases below it")
    {
        auto top = makeTree();
        auto& focused = addButton(top.root(), "Top", 2, 10.0f, 10.0f);
        top.layout(viewSize);
        auto below = makeTree();
        addButton(below.root(), "Below", 3, 300.0f, 10.0f);
        below.layout(viewSize);
        const std::array canvases{
            CanvasInputTarget{ .entity = entity(1), .tree = &top, .sortOrder = 1 },
            CanvasInputTarget{ .entity = entity(2), .tree = &below, .sortOrder = 0 },
        };
        static_cast<void>(routeCanvasInput(canvases, keys(ui::InputKey::Tab), viewSize));
        REQUIRE(top.focused() == &focused);
        CHECK(below.focused() == nullptr);
        CHECK(presses(routeCanvasInput(canvases, keys(ui::InputKey::Space), viewSize)) == std::vector{ std::pair{ entity(1), std::string{ "Top" } } });
    }

    TEST_CASE("a canvas below one with the focus still gets the keys that one doesn't read")
    {
        auto top = makeTree();
        auto& focused = addButton(top.root(), "Top", 2, 10.0f, 10.0f);
        top.layout(viewSize);
        auto below = makeTree();
        auto& lower = addButton(below.root(), "Below", 3, 300.0f, 10.0f);
        below.layout(viewSize);
        const std::array canvases{
            CanvasInputTarget{ .entity = entity(1), .tree = &top, .sortOrder = 1 },
            CanvasInputTarget{ .entity = entity(2), .tree = &below, .sortOrder = 0 },
        };
        static_cast<void>(click(canvases, 350.0f, 30.0f));
        REQUIRE(below.focused() == &lower);
        static_cast<void>(routeCanvasInput(canvases, keys(ui::InputKey::Tab), viewSize));
        REQUIRE(top.focused() == &focused);
        CHECK(below.focused() == &lower); // The top took Tab

        // The keys the top reads press its Button only
        CHECK(presses(routeCanvasInput(canvases, keys(ui::InputKey::Enter | ui::InputKey::Space), viewSize)) == std::vector{ std::pair{ entity(1), std::string{ "Top" } }, std::pair{ entity(1), std::string{ "Top" } } });

        // Escape drops the top's focus and reaches the modal canvas below, which cancels
        below.setModal(true);
        const auto escaped = routeCanvasInput(canvases, keys(ui::InputKey::Escape), viewSize);
        CHECK(top.focused() == nullptr);
        REQUIRE(escaped.events.size() == 1);
        const auto* cancel = std::get_if<CanvasCancelled>(&escaped.events.front());
        REQUIRE(cancel != nullptr);
        CHECK(cancel->canvas == entity(2));
    }

    TEST_CASE("the game keeps W while a HUD Button has the focus and loses every key under a modal canvas")
    {
        using platform::Key;
        auto hud = makeTree();
        auto& jump = addButton(hud.root(), "Jump", 2, 10.0f, 10.0f);
        hud.layout(viewSize);
        const std::array canvases{ CanvasInputTarget{ .entity = entity(1), .tree = &hud } };

        platform::InputMap map;
        REQUIRE(map.addAction("Forward", { Key::W }));
        REQUIRE(map.addAction("Jump", { Key::Space }));
        platform::InputState state;
        state.setMap(std::move(map));
        state.beginFrame();
        for (const Key key : { Key::W, Key::Space, Key::Tab, Key::LeftShift })
            state.apply(platform::KeyEvent{ key, platform::KeyAction::Press });
        const auto gameSees = [&](const CanvasInputResult& consumed) {
            const auto capture = withCanvasCapture({}, consumed);
            state.setCaptured(capture.keyboard, capture.mouse, capture.keys);
        };

        const auto clicked = click(canvases, 50.0f, 30.0f);
        REQUIRE(hud.focused() == &jump);
        CHECK_FALSE(clicked.keyboardConsumed);
        gameSees(clicked);
        CHECK(state.keyDown(Key::W));
        CHECK(state.action("Forward").down());
        CHECK_FALSE(state.keyDown(Key::Space)); // Presses the focused Button instead
        CHECK_FALSE(state.action("Jump").down());
        CHECK_FALSE(state.keyDown(Key::Tab));
        CHECK_FALSE(state.keyDown(Key::LeftShift));

        // Escape drops the focus and leaves every key to the game again
        const auto escaped = routeCanvasInput(canvases, keys(ui::InputKey::Escape), viewSize);
        CHECK(escaped.events.empty());
        CHECK(hud.focused() == nullptr);
        gameSees(escaped);
        CHECK(state.keyDown(Key::Space));
        CHECK(state.keyDown(Key::W));

        hud.setModal(true);
        gameSees(routeCanvasInput(canvases, ui::InputFrame{}, viewSize));
        CHECK_FALSE(state.keyDown(Key::W));
        CHECK_FALSE(state.action("Forward").down());
    }

    TEST_CASE("a hidden canvas takes nothing")
    {
        auto hidden = makeTree();
        auto& button = addButton(hidden.root(), "Hidden", 2, 10.0f, 10.0f);
        hidden.setModal(true);
        hidden.layout(viewSize);
        auto shown = makeTree();
        auto& under = addButton(shown.root(), "Under", 3, 10.0f, 10.0f);
        shown.layout(viewSize);
        const std::array canvases{
            CanvasInputTarget{ .entity = entity(1), .tree = &hidden, .sortOrder = 1, .visible = false },
            CanvasInputTarget{ .entity = entity(2), .tree = &shown, .sortOrder = 0 },
        };

        CHECK(presses(click(canvases, 50.0f, 30.0f)) == std::vector{ std::pair{ entity(2), std::string{ "Under" } } });
        CHECK_FALSE(button.isHovered());
        CHECK(under.isHovered());
        const auto tabbed = routeCanvasInput(std::span{ canvases }.first(1), keys(ui::InputKey::Tab), viewSize);
        CHECK_FALSE(tabbed.keyboardConsumed);
        CHECK_FALSE(tabbed.pointerConsumed);
        CHECK(hidden.focused() == nullptr);
    }

    TEST_CASE("each canvas gets the cursor in its own pixels")
    {
        // Laid out at half the view's size, as for a view that showed it smaller
        auto tree = makeTree();
        auto& button = addButton(tree.root(), "Half", 2, 10.0f, 10.0f);
        tree.layout({ 400.0f, 300.0f });
        const std::array canvases{ CanvasInputTarget{ .entity = entity(1), .tree = &tree } };

        CHECK(routeCanvasInput(canvases, move(100.0f, 60.0f), viewSize).pointerConsumed);
        CHECK(button.isHovered());
        CHECK_FALSE(routeCanvasInput(canvases, move(10.0f, 10.0f), viewSize).pointerConsumed);
        // Outside the view: no cursor
        CHECK_FALSE(routeCanvasInput(canvases, move(-10.0f, 60.0f), viewSize).pointerConsumed);

        // A tree not laid out yet gets no cursor
        auto fresh = makeTree();
        addButton(fresh.root(), "Fresh", 3, 0.0f, 0.0f);
        const std::array unlaid{ CanvasInputTarget{ .entity = entity(2), .tree = &fresh } };
        CHECK_FALSE(routeCanvasInput(unlaid, move(5.0f, 5.0f), viewSize).pointerConsumed);
    }

    TEST_CASE("canvases are laid out on the game view last")
    {
        using render_passes::ViewPlan;
        // The main views come first in the plan; the shadow views after them are no canvas's
        const auto plan = ViewPlan::create({ .views = { { .name = "Play" }, { .name = "Edit" }, { .name = "Map" } }, .shadows = true });

        CHECK(canvasLayoutOrder(plan, "Play") == std::vector<std::uint32_t>{ 1, 2, 0 });
        CHECK(canvasLayoutOrder(plan, "Edit") == std::vector<std::uint32_t>{ 0, 2, 1 });
        CHECK(canvasLayoutOrder(plan, "Map") == std::vector<std::uint32_t>{ 0, 1, 2 });
        // No game view of its own, or one the plan lacks: the plan's order
        CHECK(canvasLayoutOrder(plan, "") == std::vector<std::uint32_t>{ 0, 1, 2 });
        CHECK(canvasLayoutOrder(plan, "Gone") == std::vector<std::uint32_t>{ 0, 1, 2 });
    }

    TEST_CASE("a click at a Button's place in the game view presses it beside a main view of another aspect ratio")
    {
        using render_passes::ViewPlan;
        // The game view comes first; a wider view after it would leave its layout in the tree if laid out last
        const auto plan = ViewPlan::create({ .views = {
                                                 { .name = "Play", .extent = rhi::Extent2D{ 800, 600 } },
                                                 { .name = "Wide", .extent = rhi::Extent2D{ 1600, 600 } },
                                             } });
        auto tree = makeTree();
        addButton(tree.root(), "Start", 2, 300.0f, 10.0f);
        // As CanvasFrameBuilder::build lays the tree out
        for (const auto index : canvasLayoutOrder(plan, "Play"))
        {
            const auto extent = *plan.view(index).extent;
            tree.layout({ static_cast<float>(extent.x), static_cast<float>(extent.y) });
        }
        const std::array canvases{ CanvasInputTarget{ .entity = entity(1), .tree = &tree } };

        const auto clicked = click(canvases, 350.0f, 30.0f);
        CHECK(clicked.pointerConsumed);
        CHECK(presses(clicked) == std::vector<std::pair<world::Entity, std::string>>{ { entity(1), "Start" } });
    }

    TEST_CASE("a value change carries its control's ID, path and value")
    {
        auto tree = makeTree();
        auto& panel = tree.root().emplaceChild<ui::Control>();
        panel.setName("Panel");
        panel.setOffsets({ 0.0f, 0.0f, 400.0f, 400.0f });
        auto& slider = panel.emplaceChild<ui::Slider>();
        slider.setName("Volume");
        slider.setId(ui::ControlId{ 9 });
        slider.setOffsets({ 0.0f, 100.0f, 216.0f, 120.0f });
        tree.layout(viewSize);
        const std::array canvases{ CanvasInputTarget{ .entity = entity(4), .tree = &tree } };

        static_cast<void>(routeCanvasInput(canvases, keys(ui::InputKey::Tab), viewSize));
        REQUIRE(tree.focused() == &slider);
        const auto stepped = routeCanvasInput(canvases, keys(ui::InputKey::Right), viewSize);
        REQUIRE(stepped.events.size() == 1);
        const auto* changed = std::get_if<ControlValueChanged>(&stepped.events.front());
        REQUIRE(changed != nullptr);
        CHECK(changed->canvas == entity(4));
        CHECK(changed->control == ui::ControlId{ 9 });
        CHECK(changed->path == "Panel/Volume");
        CHECK(changed->value == doctest::Approx(slider.value()));
    }

    TEST_CASE("a control path joins the names below the root")
    {
        auto tree = makeTree();
        tree.root().setName("Root");
        auto& hud = tree.root().emplaceChild<ui::Control>();
        hud.setName("Hud");
        auto& score = hud.emplaceChild<ui::Label>("0");
        score.setName("Score");
        CHECK(controlPath(tree.root()).empty());
        CHECK(controlPath(hud) == "Hud");
        CHECK(controlPath(score) == "Hud/Score");
        CHECK(tree.find(controlPath(score)) == &score);
    }

    TEST_CASE("the game loses the input the shell keeps and the canvases consumed")
    {
        const CanvasInputResult none;
        const CanvasInputResult pointer{ .pointerConsumed = true };
        const CanvasInputResult keyboard{ .keyboardConsumed = true };

        const auto nothing = withCanvasCapture({}, none);
        CHECK_FALSE(nothing.keyboard);
        CHECK_FALSE(nothing.mouse);
        const auto fromPointer = withCanvasCapture({}, pointer);
        CHECK(fromPointer.mouse);
        CHECK_FALSE(fromPointer.keyboard);
        const auto fromKeyboard = withCanvasCapture({}, keyboard);
        CHECK(fromKeyboard.keyboard);
        CHECK_FALSE(fromKeyboard.mouse);
        const auto shellAndCanvas = withCanvasCapture({ .keyboard = true }, pointer);
        CHECK(shellAndCanvas.keyboard);
        CHECK(shellAndCanvas.mouse);
        const auto shellAlone = withCanvasCapture({ .mouse = true }, none);
        CHECK(shellAlone.mouse);
        CHECK_FALSE(shellAlone.keyboard);
        CHECK(shellAlone.keys.empty());

        using platform::Key;
        const CanvasInputResult focused{ .keysConsumed = ui::InputKey::Tab | ui::InputKey::Enter | ui::InputKey::Space };
        const auto fromFocus = withCanvasCapture({ .keys = { Key::F1 } }, focused);
        CHECK_FALSE(fromFocus.keyboard);
        auto keys = fromFocus.keys;
        std::ranges::sort(keys);
        auto expected = std::vector{ Key::F1, Key::Tab, Key::LeftShift, Key::RightShift, Key::Enter, Key::KeyPadEnter, Key::Space };
        std::ranges::sort(expected);
        CHECK(keys == expected);
    }

    TEST_CASE("held Tab, Left and Right repeat in the canvases' input, Enter, Space and Escape don't")
    {
        using platform::Key;
        using platform::KeyAction;
        struct Case
        {
            Key key;
            ui::InputKey pressed;  // The canvases' key when it goes down
            ui::InputKey repeated; // ... and when it repeats
        };
        constexpr std::array<Case, 7> cases{ {
            { Key::Tab, ui::InputKey::Tab, ui::InputKey::Tab },
            { Key::Left, ui::InputKey::Left, ui::InputKey::Left },
            { Key::Right, ui::InputKey::Right, ui::InputKey::Right },
            { Key::Enter, ui::InputKey::Enter, ui::InputKey::None },
            { Key::KeyPadEnter, ui::InputKey::Enter, ui::InputKey::None },
            { Key::Space, ui::InputKey::Space, ui::InputKey::None },
            { Key::Escape, ui::InputKey::Escape, ui::InputKey::None },
        } };
        for (const auto& [key, pressed, repeated] : cases)
        {
            CAPTURE(static_cast<int>(key));
            platform::InputState state;
            state.beginFrame();
            state.apply(platform::KeyEvent{ key, KeyAction::Press });
            CHECK(canvasInputFrame(state, std::nullopt).keysPressed == pressed);

            state.beginFrame();
            CHECK(canvasInputFrame(state, std::nullopt).keysPressed == ui::InputKey::None);

            state.beginFrame();
            state.apply(platform::KeyEvent{ key, KeyAction::Repeat });
            CHECK(canvasInputFrame(state, std::nullopt).keysPressed == repeated);
        }
    }

    TEST_CASE("the canvases' input carries the cursor, the primary button and Shift")
    {
        using platform::Key;
        platform::InputState state;
        state.beginFrame();
        state.apply(platform::MouseButtonEvent{ platform::MouseButton::Left, platform::KeyAction::Press });
        state.apply(platform::KeyEvent{ Key::LeftShift, platform::KeyAction::Press });
        state.apply(platform::KeyEvent{ Key::KeyPadEnter, platform::KeyAction::Press });

        const auto frame = canvasInputFrame(state, math::Float2{ 3.0f, 4.0f });
        REQUIRE(frame.cursor);
        CHECK((*frame.cursor)[0] == 3.0f);
        CHECK(frame.primaryDown);
        CHECK(frame.primaryPressed);
        CHECK_FALSE(frame.primaryReleased);
        CHECK(frame.shiftDown);
        CHECK(frame.keysPressed == ui::InputKey::Enter);
    }

    TEST_CASE("a canvas filter draws the visible canvases, none or only its canvas even when hidden")
    {
        const CanvasFilter all;
        CHECK(all.shows(entity(1), true));
        CHECK_FALSE(all.shows(entity(1), false));
        CHECK(GameShell{}.shownCanvases().kind == CanvasFilter::Kind::All);

        const CanvasFilter none{ .kind = CanvasFilter::Kind::None };
        CHECK_FALSE(none.shows(entity(1), true));

        const CanvasFilter only{ .kind = CanvasFilter::Kind::Only, .only = entity(2) };
        CHECK(only.shows(entity(2), false));
        CHECK(only.shows(entity(2), true));
        CHECK_FALSE(only.shows(entity(1), true));
        // Only with no entity (the edited canvas is gone) draws nothing
        const CanvasFilter gone{ .kind = CanvasFilter::Kind::Only };
        CHECK_FALSE(gone.shows(world::Entity{}, true));
        CHECK_FALSE(gone.shows(entity(1), true));
    }
}
