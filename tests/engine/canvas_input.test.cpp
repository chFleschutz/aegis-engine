#include <doctest/doctest.h>

import std;
import aegis.core;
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

// A control that takes the focus and answers as a text field would, and records the text it got. What it typed is a
// TextChanged with its whole text; a paste is a TextSubmitted with the pasted text and an ItemActivated of 'activates'.
// It overrides only the hooks that carry no pointer position, key or wheel.
class TextProbe : public ui::Control
{
public:
    TextProbe()
    {
        setMouseFilter(ui::MouseFilter::Stop);
        setFocusMode(ui::FocusMode::All);
    }

    // What the control answers
    ui::InputKey reads{ ui::InputKey::None }; // keysRead()
    bool text{ true };                        // takesText()
    std::optional<std::string> typeCopies;    // The clipboard text of typed text
    std::optional<std::string> releaseCopies; // The clipboard text of a press released over it
    float activates{ 0.0f };                  // The item a paste activates

    // What it got
    std::string entered;
    std::string pasteGot;

    [[nodiscard]] auto keysRead() const -> ui::InputKey override { return reads; }
    [[nodiscard]] auto takesText() const -> bool override { return text; }

protected:
    void pointerReleased(bool over, ui::InputResponse& response) override
    {
        if (over && releaseCopies)
            response.clipboard = releaseCopies;
    }
    void textEntered(std::string_view typed, ui::InputResponse& response) override
    {
        entered += typed;
        if (typeCopies)
            response.clipboard = typeCopies;
        emit(response, ui::ControlEventKind::TextChanged, entered);
    }
    void pasted(std::string_view pastedText, ui::InputResponse& response) override
    {
        pasteGot += pastedText;
        emit(response, ui::ControlEventKind::TextSubmitted, std::string{ pastedText });
        emit(response, ui::ControlEventKind::ItemActivated, activates);
    }
};

// A TextProbe named 'name' below 'parent', at (x, y) with a size of 100x40, with the control ID 'id'
auto addProbe(ui::Control& parent, std::string name, std::uint64_t id, float x, float y) -> TextProbe&
{
    auto& probe = parent.emplaceChild<TextProbe>();
    probe.setName(std::move(name));
    probe.setId(ui::ControlId{ id });
    probe.setOffsets({ x, y, x + 100.0f, y + 40.0f });
    return probe;
}

auto typed(std::string text, std::optional<std::string> paste = std::nullopt) -> ui::InputFrame
{
    return { .text = std::move(text), .paste = std::move(paste) };
}

// 'keys' sorted, to compare a capture's keys whatever their order
auto sorted(std::vector<platform::Key> keys) -> std::vector<platform::Key>
{
    std::ranges::sort(keys);
    return keys;
}

// A frame of 'state' in which 'keys' went down, after one in which 'held' did
auto pressAfter(platform::InputState& state, std::initializer_list<platform::Key> held, std::initializer_list<platform::Key> keys) -> void
{
    state = platform::InputState{};
    state.beginFrame();
    for (const auto key : held)
        state.apply(platform::KeyEvent{ key, platform::KeyAction::Press });
    state.beginFrame();
    for (const auto key : keys)
        state.apply(platform::KeyEvent{ key, platform::KeyAction::Press });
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
        // A view with a world of its own shows none of the shown world's canvases
        const auto preview = ViewPlan::create({ .views = { { .name = "Play" }, { .name = "Preview", .ownWorld = true }, { .name = "Edit" } } });
        CHECK(canvasLayoutOrder(preview, "Play") == std::vector<std::uint32_t>{ 2, 0 });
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

        // An internal child and the controls below one have none
        auto& part = hud.addInternalChild(std::make_unique<ui::Control>());
        part.setName("Part");
        auto& below = part.emplaceChild<ui::Control>();
        below.setName("Below");
        CHECK(controlPath(part).empty());
        CHECK(controlPath(below).empty());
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

    TEST_CASE("held Tab, arrows, PageUp, PageDown, Backspace and Delete repeat in the canvases' input, the other keys don't")
    {
        using platform::Key;
        using platform::KeyAction;
        struct Case
        {
            Key key;
            ui::InputKey pressed;  // The canvases' key when it goes down
            ui::InputKey repeated; // ... and when it repeats
        };
        constexpr std::array<Case, 15> cases{ {
            { Key::Tab, ui::InputKey::Tab, ui::InputKey::Tab },
            { Key::Left, ui::InputKey::Left, ui::InputKey::Left },
            { Key::Right, ui::InputKey::Right, ui::InputKey::Right },
            { Key::Up, ui::InputKey::Up, ui::InputKey::Up },
            { Key::Down, ui::InputKey::Down, ui::InputKey::Down },
            { Key::PageUp, ui::InputKey::PageUp, ui::InputKey::PageUp },
            { Key::PageDown, ui::InputKey::PageDown, ui::InputKey::PageDown },
            { Key::Backspace, ui::InputKey::Backspace, ui::InputKey::Backspace },
            { Key::Delete, ui::InputKey::Delete, ui::InputKey::Delete },
            { Key::Home, ui::InputKey::Home, ui::InputKey::None },
            { Key::End, ui::InputKey::End, ui::InputKey::None },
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
            CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == pressed);

            state.beginFrame();
            CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == ui::InputKey::None);

            state.beginFrame();
            state.apply(platform::KeyEvent{ key, KeyAction::Repeat });
            CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == repeated);
        }
    }

    TEST_CASE("the canvases' input carries the wheel, the typed text and the time")
    {
        using platform::Key;
        platform::InputState state;
        state.beginFrame();
        state.apply(platform::ScrollEvent{ -1.0, 2.0 });
        state.apply(platform::CharEvent{ U'h' });
        state.apply(platform::CharEvent{ U'\u00E9' });
        state.apply(platform::KeyEvent{ Key::Down, platform::KeyAction::Press });

        const auto frame = canvasInputFrame(state, std::nullopt, 12.5);
        CHECK(frame.wheel == math::Float2{ -1.0f, 2.0f });
        CHECK(frame.text == "h\xC3\xA9");
        CHECK(frame.time == 12.5);
        CHECK(frame.keysPressed == ui::InputKey::Down);
        CHECK_FALSE(frame.paste);

        // What the shell keeps doesn't reach the canvases: its mouse capture takes the wheel, its text capture the keys
        // and the text
        state.setCaptured(false, true);
        CHECK(canvasInputFrame(state, std::nullopt, 12.5).wheel == math::Float2{});
        CHECK(canvasInputFrame(state, std::nullopt, 12.5).text == "h\xC3\xA9");
        state.setCaptured(false, false, {}, true);
        const auto hidden = canvasInputFrame(state, std::nullopt, 12.5);
        CHECK(hidden.text.empty());
        CHECK(hidden.keysPressed == ui::InputKey::None);
        CHECK(hidden.wheel == math::Float2{ -1.0f, 2.0f });
    }

    TEST_CASE("A, C and X with Control are the commands, and with Alt too they are none")
    {
        using platform::Key;
        struct Case
        {
            Key key;
            ui::InputKey command;
        };
        constexpr std::array<Case, 3> cases{ { { Key::A, ui::InputKey::SelectAll }, { Key::C, ui::InputKey::Copy }, { Key::X, ui::InputKey::Cut } } };
        platform::InputState state;
        for (const auto& [key, command] : cases)
        {
            CAPTURE(static_cast<int>(key));
            for (const Key control : { Key::LeftControl, Key::RightControl })
            {
                pressAfter(state, { control }, { key });
                CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == command);
                // Both going down in one frame count too
                pressAfter(state, {}, { control, key });
                CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == command);
                // AltGr is Control with Alt, and types a character instead
                for (const Key alt : { Key::LeftAlt, Key::RightAlt })
                {
                    pressAfter(state, { control, alt }, { key });
                    CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == ui::InputKey::None);
                }
            }
            // The letter alone, or with Shift or Alt, is no command
            pressAfter(state, {}, { key });
            CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == ui::InputKey::None);
            pressAfter(state, { Key::LeftShift }, { key });
            CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == ui::InputKey::None);
            pressAfter(state, { Key::LeftAlt }, { key });
            CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == ui::InputKey::None);
            // Held, the command doesn't repeat
            pressAfter(state, { Key::LeftControl, key }, {});
            state.apply(platform::KeyEvent{ key, platform::KeyAction::Repeat });
            CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == ui::InputKey::None);
        }
        // All three in one frame, beside a key
        pressAfter(state, { Key::RightControl }, { Key::A, Key::C, Key::X, Key::Delete });
        CHECK(canvasInputFrame(state, std::nullopt, 0.0).keysPressed == (ui::InputKey::SelectAll | ui::InputKey::Copy | ui::InputKey::Cut | ui::InputKey::Delete));
    }

    TEST_CASE("the clipboard is read only when V goes down with Control and without Alt")
    {
        using platform::Key;
        std::uint32_t reads = 0;
        const std::function<std::string()> clipboard = [&reads] {
            ++reads;
            return std::string{ "clip" };
        };
        platform::InputState state;

        // Nothing pressed, another command, V alone and V with AltGr read nothing
        state.beginFrame();
        CHECK_FALSE(canvasInputFrame(state, std::nullopt, 0.0, clipboard).paste);
        pressAfter(state, { Key::LeftControl }, { Key::C });
        CHECK_FALSE(canvasInputFrame(state, std::nullopt, 0.0, clipboard).paste);
        pressAfter(state, {}, { Key::V });
        CHECK_FALSE(canvasInputFrame(state, std::nullopt, 0.0, clipboard).paste);
        for (const Key alt : { Key::LeftAlt, Key::RightAlt })
        {
            pressAfter(state, { Key::LeftControl, alt }, { Key::V });
            CHECK_FALSE(canvasInputFrame(state, std::nullopt, 0.0, clipboard).paste);
        }
        CHECK(reads == 0);

        for (const Key control : { Key::LeftControl, Key::RightControl })
        {
            reads = 0;
            pressAfter(state, { control }, { Key::V });
            const auto pasted = canvasInputFrame(state, std::nullopt, 0.0, clipboard);
            CHECK(pasted.paste == std::optional<std::string>{ "clip" });
            CHECK(pasted.keysPressed == ui::InputKey::None); // A paste is no key
            CHECK(reads == 1);

            // Held on, and repeating, it pastes no more
            state.beginFrame();
            CHECK_FALSE(canvasInputFrame(state, std::nullopt, 0.0, clipboard).paste);
            state.beginFrame();
            state.apply(platform::KeyEvent{ Key::V, platform::KeyAction::Repeat });
            CHECK_FALSE(canvasInputFrame(state, std::nullopt, 0.0, clipboard).paste);
            CHECK(reads == 1);
        }

        // Without a clipboard there is no paste
        pressAfter(state, { Key::LeftControl }, { Key::V });
        CHECK_FALSE(canvasInputFrame(state, std::nullopt, 0.0).paste);
    }

    TEST_CASE("a consumed key or command keeps its platform keys from the game")
    {
        using platform::Key;
        const CanvasInputResult list{ .keysConsumed = ui::InputKey::Up | ui::InputKey::Down | ui::InputKey::Home | ui::InputKey::End | ui::InputKey::PageUp | ui::InputKey::PageDown };
        CHECK(sorted(withCanvasCapture({}, list).keys) == sorted({ Key::Up, Key::Down, Key::Home, Key::End, Key::PageUp, Key::PageDown }));
        const CanvasInputResult erasing{ .keysConsumed = ui::InputKey::Backspace | ui::InputKey::Delete };
        CHECK(sorted(withCanvasCapture({}, erasing).keys) == sorted({ Key::Backspace, Key::Delete }));

        // A command: its letter key and both Control keys, as Tab takes both Shift keys
        const CanvasInputResult selecting{ .keysConsumed = ui::InputKey::SelectAll };
        CHECK(sorted(withCanvasCapture({}, selecting).keys) == sorted({ Key::A, Key::LeftControl, Key::RightControl }));
        const CanvasInputResult copying{ .keysConsumed = ui::InputKey::Copy | ui::InputKey::Cut };
        const auto capture = withCanvasCapture({ .keys = { Key::F1 } }, copying);
        CHECK(sorted(capture.keys) == sorted({ Key::F1, Key::C, Key::X, Key::LeftControl, Key::RightControl }));
        CHECK_FALSE(capture.text);
        CHECK_FALSE(capture.keyboard);

        // The game then reads neither the letter nor Control, and still the keys beside them
        platform::InputState state;
        state.beginFrame();
        for (const Key key : { Key::LeftControl, Key::C, Key::V, Key::W })
            state.apply(platform::KeyEvent{ key, platform::KeyAction::Press });
        state.setCaptured(capture.keyboard, capture.mouse, capture.keys, capture.text);
        CHECK_FALSE(state.keyDown(Key::C));
        CHECK_FALSE(state.keyDown(Key::LeftControl));
        CHECK(state.keyDown(Key::V));
        CHECK(state.keyDown(Key::W));
    }

    TEST_CASE("the text focus captures the typing, which hides every key and the text from the game but not the gamepad")
    {
        using platform::Key;
        auto tree = makeTree();
        auto& field = addProbe(tree.root(), "Name", 2, 10.0f, 10.0f);
        tree.layout(viewSize);
        const std::array canvases{ CanvasInputTarget{ .entity = entity(1), .tree = &tree } };
        tree.setFocus(&field);

        const auto typing = routeCanvasInput(canvases, typed("a"), viewSize);
        CHECK(typing.textFocus);
        CHECK_FALSE(typing.keyboardConsumed); // Not modal: the gamepad stays the game's
        CHECK(field.entered == "a");

        const auto capture = withCanvasCapture({ .keys = { Key::F1 } }, typing);
        CHECK(capture.text);
        CHECK_FALSE(capture.keyboard);
        CHECK(capture.keys == std::vector{ Key::F1 }); // One flag, no list of every key

        platform::InputMap map;
        REQUIRE(map.addAction("Jump", { Key::Space, platform::GamepadButton::A }));
        platform::InputState state;
        state.setMap(std::move(map));
        state.beginFrame();
        for (const Key key : { Key::W, Key::Space, Key::Escape, Key::LeftControl })
            state.apply(platform::KeyEvent{ key, platform::KeyAction::Press });
        state.apply(platform::CharEvent{ U'w' });
        platform::GamepadEvent gamepad{ .connected = true };
        gamepad.buttons[static_cast<std::size_t>(platform::GamepadButton::B)] = true;
        state.apply(gamepad);
        state.setCaptured(capture.keyboard, capture.mouse, capture.keys, capture.text);
        CHECK_FALSE(state.keyDown(Key::W));
        CHECK_FALSE(state.keyDown(Key::Escape));
        CHECK_FALSE(state.keyDown(Key::LeftControl));
        CHECK_FALSE(state.action("Jump").down());
        CHECK(state.text().empty());
        CHECK(state.gamepadDown(platform::GamepadButton::B));
        gamepad.buttons[static_cast<std::size_t>(platform::GamepadButton::A)] = true;
        state.apply(gamepad);
        CHECK(state.action("Jump").down());

        // A shell's own text capture stays, with or without the canvases'
        CHECK(withCanvasCapture({ .text = true }, CanvasInputResult{}).text);
        CHECK_FALSE(withCanvasCapture({}, CanvasInputResult{}).text);

        // Without the text focus the game has its keys and its text again
        tree.setFocus(nullptr);
        const auto idle = routeCanvasInput(canvases, typed("b"), viewSize);
        CHECK_FALSE(idle.textFocus);
        CHECK(field.entered == "a");
        const auto released = withCanvasCapture({}, idle);
        state.setCaptured(released.keyboard, released.mouse, released.keys, released.text);
        CHECK(state.keyDown(Key::W));
        CHECK(state.text() == "w");
    }

    TEST_CASE("the text focus is reported on the frame whose Escape drops it and not on the next")
    {
        // What the shell's frame reads a frame later (FrameContext::canvasTextFocus)
        auto tree = makeTree();
        auto& field = addProbe(tree.root(), "Name", 2, 10.0f, 10.0f);
        tree.layout(viewSize);
        const std::array canvases{ CanvasInputTarget{ .entity = entity(1), .tree = &tree } };

        CHECK_FALSE(routeCanvasInput(canvases, ui::InputFrame{}, viewSize).textFocus);
        tree.setFocus(&field);
        CHECK(routeCanvasInput(canvases, ui::InputFrame{}, viewSize).textFocus);
        const auto escaped = routeCanvasInput(canvases, keys(ui::InputKey::Escape), viewSize);
        CHECK(escaped.textFocus); // That Escape was the field's
        CHECK(core::hasFlag(escaped.keysConsumed, ui::InputKey::Escape));
        CHECK(tree.focused() == nullptr);
        CHECK_FALSE(routeCanvasInput(canvases, ui::InputFrame{}, viewSize).textFocus);

        // A control with the focus that takes no text is no text focus
        field.text = false;
        tree.setFocus(&field);
        CHECK_FALSE(routeCanvasInput(canvases, ui::InputFrame{}, viewSize).textFocus);
    }

    TEST_CASE("a canvas below one that took the pointer gets no wheel, and below one with the keyboard or the text focus no text and no paste")
    {
        const ui::InputFrame frame{
            .cursor = math::Float2{ 5.0f, 6.0f },
            .primaryDown = true,
            .primaryPressed = true,
            .keysPressed = ui::InputKey::Tab | ui::InputKey::Delete | ui::InputKey::Copy,
            .shiftDown = true,
            .wheel = { 0.0f, -3.0f },
            .text = "t",
            .paste = "p",
            .time = 4.0,
        };

        const auto free = canvasFrameBelow(frame, {});
        CHECK(free.cursor == frame.cursor);
        CHECK(free.wheel == frame.wheel);
        CHECK(free.text == "t");
        CHECK(free.paste == std::optional<std::string>{ "p" });
        CHECK(free.keysPressed == frame.keysPressed);
        CHECK(free.time == 4.0);

        const auto belowPointer = canvasFrameBelow(frame, { .pointerConsumed = true });
        CHECK_FALSE(belowPointer.cursor);
        CHECK_FALSE(belowPointer.primaryDown);
        CHECK_FALSE(belowPointer.primaryPressed);
        CHECK(belowPointer.wheel == math::Float2{});
        CHECK(belowPointer.text == "t"); // The keyboard's side is untouched
        CHECK(belowPointer.paste == std::optional<std::string>{ "p" });
        CHECK(belowPointer.keysPressed == frame.keysPressed);

        for (const CanvasInputResult& above : { CanvasInputResult{ .keyboardConsumed = true }, CanvasInputResult{ .keysConsumed = ui::InputKey::Tab, .textFocus = true } })
        {
            const auto below = canvasFrameBelow(frame, above);
            CHECK(below.text.empty());
            CHECK_FALSE(below.paste);
            CHECK(below.keysPressed == ui::InputKey::None);
            CHECK_FALSE(below.shiftDown);
            CHECK(below.wheel == frame.wheel); // The pointer's side is untouched
            CHECK(below.cursor == frame.cursor);
        }

        // A canvas with the focus takes the keys it reads only, and the text passes it
        const auto belowFocus = canvasFrameBelow(frame, { .keysConsumed = ui::InputKey::Copy });
        CHECK(belowFocus.keysPressed == (ui::InputKey::Tab | ui::InputKey::Delete));
        CHECK(belowFocus.shiftDown);
        CHECK(belowFocus.text == "t");
        CHECK(belowFocus.paste == std::optional<std::string>{ "p" });
    }

    TEST_CASE("typed text and a paste go to the topmost canvas that has the text focus")
    {
        auto top = makeTree();
        auto& upper = addProbe(top.root(), "Upper", 2, 10.0f, 10.0f);
        top.layout(viewSize);
        auto below = makeTree();
        auto& lower = addProbe(below.root(), "Lower", 3, 300.0f, 10.0f);
        below.layout(viewSize);
        const std::array canvases{
            CanvasInputTarget{ .entity = entity(1), .tree = &top, .sortOrder = 1 },
            CanvasInputTarget{ .entity = entity(2), .tree = &below, .sortOrder = 0 },
        };
        top.setFocus(&upper);
        below.setFocus(&lower);

        const auto both = routeCanvasInput(canvases, typed("x", "p"), viewSize);
        CHECK(both.textFocus);
        CHECK(upper.entered == "x");
        CHECK(upper.pasteGot == "p");
        CHECK(lower.entered.empty());
        CHECK(lower.pasteGot.empty());

        // A canvas without the focus lets them pass to the one below
        top.setFocus(nullptr);
        const auto passed = routeCanvasInput(canvases, typed("y", "q"), viewSize);
        CHECK(passed.textFocus);
        CHECK(upper.entered == "x");
        CHECK(lower.entered == "y");
        CHECK(lower.pasteGot == "q");

        // ... unless it is modal: the whole keyboard is its own
        top.setModal(true);
        const auto modal = routeCanvasInput(canvases, typed("z", "r"), viewSize);
        CHECK(modal.keyboardConsumed);
        CHECK(lower.entered == "y");
        CHECK(lower.pasteGot == "q");
    }

    TEST_CASE("of the clipboard texts of several canvases in one frame the topmost canvas's wins")
    {
        // One canvas copies what is typed into its field, the other on a click of its control beside it
        auto fields = makeTree();
        auto& field = addProbe(fields.root(), "Field", 2, 10.0f, 10.0f);
        field.typeCopies = "typed";
        fields.layout(viewSize);
        auto buttons = makeTree();
        auto& copy = addProbe(buttons.root(), "Copy", 3, 300.0f, 10.0f);
        copy.text = false;
        copy.setFocusMode(ui::FocusMode::None);
        copy.releaseCopies = "clicked";
        buttons.layout(viewSize);

        const auto run = [&](std::int32_t fieldsOrder, std::int32_t buttonsOrder) {
            const std::array canvases{
                CanvasInputTarget{ .entity = entity(1), .tree = &fields, .sortOrder = fieldsOrder },
                CanvasInputTarget{ .entity = entity(2), .tree = &buttons, .sortOrder = buttonsOrder },
            };
            static_cast<void>(routeCanvasInput(canvases, { .cursor = math::Float2{ 350.0f, 30.0f }, .primaryDown = true, .primaryPressed = true }, viewSize));
            // The press, on nothing of the fields' canvas, dropped its focus where that canvas is on top
            fields.setFocus(&field);
            return routeCanvasInput(canvases, { .cursor = math::Float2{ 350.0f, 30.0f }, .primaryReleased = true, .text = "k" }, viewSize);
        };
        CHECK(run(1, 0).clipboard == std::optional<std::string>{ "typed" });
        CHECK(run(0, 1).clipboard == std::optional<std::string>{ "clicked" });
        CHECK(field.entered == "kk"); // Both frames reached both canvases

        // One alone, and none
        const std::array alone{ CanvasInputTarget{ .entity = entity(2), .tree = &buttons } };
        static_cast<void>(routeCanvasInput(alone, { .cursor = math::Float2{ 350.0f, 30.0f }, .primaryDown = true, .primaryPressed = true }, viewSize));
        CHECK(routeCanvasInput(alone, { .cursor = math::Float2{ 350.0f, 30.0f }, .primaryReleased = true }, viewSize).clipboard == std::optional<std::string>{ "clicked" });
        CHECK_FALSE(routeCanvasInput(alone, move(350.0f, 30.0f), viewSize).clipboard);
    }

    TEST_CASE("a headless cursor reaches the canvases' input once one is placed, in the target's pixels")
    {
        constexpr rhi::Extent2D extent{ 800, 600 };
        platform::InputState state;
        CHECK_FALSE(headlessCursor(state, extent)); // Not the origin: no cursor yet
        state.beginFrame();
        state.apply(platform::KeyEvent{ platform::Key::W, platform::KeyAction::Press });
        CHECK_FALSE(headlessCursor(state, extent));

        auto tree = makeTree();
        auto& button = addButton(tree.root(), "Start", 2, 100.0f, 20.0f);
        tree.layout(viewSize);
        const std::array canvases{ CanvasInputTarget{ .entity = entity(1), .tree = &tree } };

        // A check's platform events click the Button: the cursor, then the button down and up
        state.apply(platform::CursorEvent{ 120.5, 40.0 });
        const auto cursor = headlessCursor(state, extent);
        REQUIRE(cursor);
        CHECK(*cursor == math::Float2{ 120.5f, 40.0f });
        state.apply(platform::MouseButtonEvent{ platform::MouseButton::Left, platform::KeyAction::Press });
        const auto pressed = routeCanvasInput(canvases, canvasInputFrame(state, headlessCursor(state, extent), 1.0), viewSize);
        CHECK(pressed.pointerConsumed);
        CHECK(button.isHovered());
        state.beginFrame();
        state.apply(platform::MouseButtonEvent{ platform::MouseButton::Left, platform::KeyAction::Release });
        CHECK(presses(routeCanvasInput(canvases, canvasInputFrame(state, headlessCursor(state, extent), 1.0), viewSize)) == std::vector{ std::pair{ entity(1), std::string{ "Start" } } });

        // Placed, it counts as well; outside the target there is none
        platform::InputState placed;
        placed.placeCursor({ 799.0, 599.0 });
        CHECK(headlessCursor(placed, extent));
        placed.placeCursor({ 800.0, 10.0 });
        CHECK_FALSE(headlessCursor(placed, extent));
        placed.placeCursor({ 10.0, 600.0 });
        CHECK_FALSE(headlessCursor(placed, extent));
        placed.placeCursor({ -0.5, 10.0 });
        CHECK_FALSE(headlessCursor(placed, extent));
    }

    TEST_CASE("a fed frame takes the engine's time and keeps the rest")
    {
        const auto fed = fedCanvasFrame({ .cursor = math::Float2{ 3.0f, 4.0f }, .primaryPressed = true, .keysPressed = ui::InputKey::Copy, .text = "t", .paste = "p", .time = 99.0 }, 2.5);
        CHECK(fed.time == 2.5);
        CHECK(fed.cursor == std::optional{ math::Float2{ 3.0f, 4.0f } });
        CHECK(fed.primaryPressed);
        CHECK(fed.keysPressed == ui::InputKey::Copy);
        CHECK(fed.text == "t");
        CHECK(fed.paste == std::optional<std::string>{ "p" });
    }

    TEST_CASE("the text and item events carry their control's ID and path with the text or the index")
    {
        auto tree = makeTree();
        auto& panel = tree.root().emplaceChild<ui::Control>();
        panel.setName("Panel");
        panel.setOffsets({ 0.0f, 0.0f, 400.0f, 400.0f });
        auto& field = addProbe(panel, "Name", 9, 10.0f, 10.0f);
        field.activates = 7.0f;
        tree.layout(viewSize);
        const std::array canvases{ CanvasInputTarget{ .entity = entity(4), .tree = &tree } };
        tree.setFocus(&field);

        static_cast<void>(routeCanvasInput(canvases, typed("Ad"), viewSize));
        const auto result = routeCanvasInput(canvases, typed("a", "pasted"), viewSize);
        REQUIRE(result.events.size() == 3);

        const auto* changed = std::get_if<ControlTextChanged>(&result.events[0]);
        REQUIRE(changed != nullptr);
        CHECK(changed->canvas == entity(4));
        CHECK(changed->control == ui::ControlId{ 9 });
        CHECK(changed->path == "Panel/Name");
        CHECK(changed->text == "Ada");

        const auto* submitted = std::get_if<ControlTextSubmitted>(&result.events[1]);
        REQUIRE(submitted != nullptr);
        CHECK(submitted->canvas == entity(4));
        CHECK(submitted->control == ui::ControlId{ 9 });
        CHECK(submitted->path == "Panel/Name");
        CHECK(submitted->text == "pasted");

        const auto* activated = std::get_if<ControlItemActivated>(&result.events[2]);
        REQUIRE(activated != nullptr);
        CHECK(activated->canvas == entity(4));
        CHECK(activated->control == ui::ControlId{ 9 });
        CHECK(activated->path == "Panel/Name");
        CHECK(activated->index == 7);
    }

    TEST_CASE("the canvases' input carries the cursor, the primary button and Shift")
    {
        using platform::Key;
        platform::InputState state;
        state.beginFrame();
        state.apply(platform::MouseButtonEvent{ platform::MouseButton::Left, platform::KeyAction::Press });
        state.apply(platform::KeyEvent{ Key::LeftShift, platform::KeyAction::Press });
        state.apply(platform::KeyEvent{ Key::KeyPadEnter, platform::KeyAction::Press });

        const auto frame = canvasInputFrame(state, math::Float2{ 3.0f, 4.0f }, 0.0);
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
        CHECK(ShellReply{}.shownCanvases.kind == CanvasFilter::Kind::All);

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
