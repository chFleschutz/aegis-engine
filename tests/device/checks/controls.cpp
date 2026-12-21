module;
#include <cstdio>

module aegis.test;

import std;
import aegis.core;
import aegis.engine;
import aegis.math;
import aegis.platform;
import aegis.ui;
import aegis.world;

#ifdef AEGIS_TEST_EXAMPLES
// The Examples game's module (AEGIS_GAME_MODULE in games/examples/game.cpp), declared as checks/gameplay.cpp does.
extern "C++"
{
namespace aegis::launch
{
auto gameModule() -> ::aegis::GameModule;
}
}
#endif

namespace aegis::test
{
namespace
{
// The view the check renders and reads back
constexpr std::string_view controlsViewName{ "Controls" };
// The entity of the scene that holds the canvas
constexpr std::string_view canvasEntityName{ "UI" };
// The document's controls (ui/controls.ui), by their control paths
constexpr std::string_view scrollPath{ "Settings/Scroll" };
constexpr std::string_view rowsPath{ "Settings/Scroll/Rows" };
constexpr std::string_view namePath{ "Fields/Form/Name" };
constexpr std::string_view qualityPath{ "Fields/Form/Quality" };
constexpr std::string_view itemsPath{ "Fields/Form/Items" };
constexpr std::string_view statusPath{ "Fields/Form/Status" };
// The items the ControlsGallery script fills the list with
constexpr std::size_t galleryItemCount{ 10'000 };

// Frames the shell waits for what it did to settle: the canvases route the frame's input in the update after the
// shell's onFrame, and the world events of an update reach the next safe points
constexpr std::uint32_t settleFrames{ 3 };
// The most frames a step that repeats (the Tab presses) may take
constexpr std::uint32_t stepFrameLimit{ 100 };
// What the check types into the Name field: Shift+W and four characters, then a Backspace leaves typedName
constexpr std::u32string_view typedText{ U"Wrenn" };
constexpr std::string_view typedName{ "Wren" };
// Ctrl+A and Ctrl+C copy typedName to the engine's clipboard, End and Ctrl+V append it from there: what Enter submits
constexpr std::string_view submittedName{ "WrenWren" };
// The Quality options, and the one Down picks from the document's selected Medium
constexpr std::int32_t documentQuality{ 1 };
constexpr std::int32_t pickedQuality{ 2 };
constexpr std::string_view pickedQualityText{ "High" };
// Two scroll positions agree within this (UI units)
constexpr float offsetEpsilon{ 0.01f };

using Pixels = std::vector<std::byte>;

auto findByName(world::Registry& registry, std::string_view name) -> world::Entity
{
    for (auto&& [entity, entityName] : registry.view<Name>().each())
    {
        if (entityName.name == name)
            return world::Entity{ entity };
    }
    return {};
}

auto center(const ui::Rect& rect) -> math::Float2
{
    return rect.position + rect.size * 0.5f;
}

auto contains(const ui::Rect& outer, const ui::Rect& inner) -> bool
{
    constexpr float slack{ 0.5f }; // A pixel's rounding
    return inner.left() >= outer.left() - slack && inner.top() >= outer.top() - slack && inner.right() <= outer.right() + slack &&
           inner.bottom() <= outer.bottom() + slack;
}

// The controls of the gallery's document in the tree of one frame
struct Gallery
{
    ui::ControlTree* tree;
    ui::ScrollContainer* scroll;
    ui::Control* rows;
    ui::LineEdit* name;
    ui::OptionButton* quality;
    ui::ItemList* items;
    ui::Label* status;
};

// What a step of the check sees in its frame
struct Step
{
    FrameContext& frame;
    platform::InputState& input;
    Gallery& gallery;
};

// One step of the check, run in one frame: done (go to the next step the next frame), not yet (run it again the next
// frame) or a failure
using StepResult = std::expected<bool, std::string>;
using StepFunction = std::function<StepResult(Step&)>;

auto key(platform::Key pressed, platform::KeyAction action) -> platform::KeyEvent
{
    return platform::KeyEvent{ .key = pressed, .action = action };
}

auto press(platform::Key pressed) -> platform::KeyEvent
{
    return key(pressed, platform::KeyAction::Press);
}

auto release(platform::Key released) -> platform::KeyEvent
{
    return key(released, platform::KeyAction::Release);
}

// Plays the controls scene into a view of its own and drives its canvas through the headless engine's input alone, as
// the platform delivers it: the wheel and Tab scroll the settings, a click and typed characters, Backspace, Ctrl+A,
// Ctrl+C, End, Ctrl+V and Enter fill and submit the Name field, a click, PageDown and Enter activate an item, and Space,
// Down and Enter pick a quality from the dropdown. The scene's ControlsGallery script writes each event into the Status
// Label, with the count of the W presses it saw. The last frame shows the dropdown open again, for --screenshot and
// --compare.
class ControlsShell final : public Shell
{
public:
    explicit ControlsShell(std::vector<std::string>& errors) :
        m_errors{ errors }
    {
        addSteps();
    }

    // The frames the check needs: one per step, and one more whose readback is the last step's frame
    [[nodiscard]] auto plannedFrames() const -> std::uint32_t
    {
        return static_cast<std::uint32_t>(m_steps.size()) + stepFrameLimit + 1;
    }

    [[nodiscard]] auto finished() const -> bool { return m_next == m_steps.size(); }
    [[nodiscard]] auto lastFrame() const -> const Pixels& { return m_lastFrame; }

    auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError> override
    {
        m_input = engine.headlessInput();
        if (!m_input)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = "--controls needs the headless input" } };
        first.renderViews = currentViews();
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        frame.update(frame.world, world::UpdateMode::Play);
        auto& events = frame.world.registry().events();
        for (const auto& submitted : events.read<ControlTextSubmitted>())
            m_submitted.push_back(submitted);
        for (const auto& activated : events.read<ControlItemActivated>())
            m_activated.push_back(activated);
        for (const auto& changed : events.read<ControlValueChanged>())
            m_valueChanges.push_back(changed);

        // What the platform delivered in the frame before has been routed and read
        m_input->beginFrame();
        if (!m_failed && !finished())
        {
            if (auto stepped = step(frame); !stepped)
            {
                m_errors.push_back(std::format("frame {} (step {}): {}", m_frame, m_next, stepped.error()));
                m_failed = true;
            }
        }
        if (finished() || m_failed)
            frame.engine.quit();
        ++m_frame;
        frame.reply.renderViews = currentViews();
        // The view has the offscreen target's extent, so the headless cursor is in its pixels
        frame.reply.gameCursor = frame.engine.windowCursor();
    }

private:
    [[nodiscard]] static auto currentViews() -> std::vector<RenderView>
    {
        return { RenderView{ .name = std::string{ controlsViewName }, .extent = controlsExtent } };
    }

    auto step(FrameContext& frame) -> std::expected<void, std::string>
    {
        auto& registry = frame.world.registry();
        const auto entity = findByName(registry, canvasEntityName);
        if (!entity || !registry.has<UiCanvas>(entity))
            return std::unexpected{ std::format("the scene has no entity '{}' with a UiCanvas", canvasEntityName) };
        auto* tree = registry.get<UiCanvas>(entity).tree();
        if (!tree && m_next == 0 && m_frame < settleFrames)
            return {}; // The canvas system builds it in the first update
        if (!tree)
            return std::unexpected{ "the canvas has no control tree" };
        Gallery gallery{
            .tree = tree,
            .scroll = tree->find<ui::ScrollContainer>(scrollPath),
            .rows = tree->find(rowsPath),
            .name = tree->find<ui::LineEdit>(namePath),
            .quality = tree->find<ui::OptionButton>(qualityPath),
            .items = tree->find<ui::ItemList>(itemsPath),
            .status = tree->find<ui::Label>(statusPath),
        };
        if (!gallery.scroll || !gallery.rows || !gallery.name || !gallery.quality || !gallery.items || !gallery.status)
            return std::unexpected{ "the canvas's tree lacks a control of ui/controls.ui (the ScrollContainer, its rows, Name, Quality, Items or Status)" };
        m_canvas = entity;

        Step current{ .frame = frame, .input = *m_input, .gallery = gallery };
        auto done = m_steps[m_next](current);
        if (!done)
            return std::unexpected{ std::move(done.error()) };
        if (*done)
        {
            ++m_next;
            m_repeats = 0;
        }
        else if (++m_repeats > stepFrameLimit)
            return std::unexpected{ std::format("the step did not finish within {} frames", stepFrameLimit) };
        return {};
    }

    // The steps, in order
    void addSteps()
    {
        addScrollSteps();
        addNameSteps();
        addItemSteps();
        addQualitySteps();
    }

    // A step that does 'act' and is done
    void then(std::function<std::expected<void, std::string>(Step&)> act)
    {
        m_steps.push_back([act = std::move(act)](Step& current) -> StepResult {
            if (auto acted = act(current); !acted)
                return std::unexpected{ std::move(acted.error()) };
            return true;
        });
    }

    // Steps that do nothing for 'frames' frames
    void wait(std::uint32_t frames = settleFrames)
    {
        for (std::uint32_t i = 0; i < frames; ++i)
            then([](Step&) -> std::expected<void, std::string> { return {}; });
    }

    // A press of 'pressed' in one step and its release in the next
    void tap(platform::Key pressed)
    {
        then([pressed](Step& current) -> std::expected<void, std::string> {
            current.input.apply(press(pressed));
            return {};
        });
        then([pressed](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(pressed));
            return {};
        });
    }

    // The cursor moved to 'where' and a click there: the primary button down in one step and up in the next
    void click(std::function<std::expected<math::Float2, std::string>(Step&)> where)
    {
        then([where = std::move(where)](Step& current) -> std::expected<void, std::string> {
            const auto at = where(current);
            if (!at)
                return std::unexpected{ at.error() };
            current.input.apply(platform::CursorEvent{ at->x, at->y });
            current.input.apply(platform::MouseButtonEvent{ .button = platform::MouseButton::Left, .action = platform::KeyAction::Press });
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(platform::MouseButtonEvent{ .button = platform::MouseButton::Left, .action = platform::KeyAction::Release });
            return {};
        });
    }

    // The settings' rows: the control of each (a CheckBox, a Slider or a LineEdit), in order
    [[nodiscard]] static auto rowValues(const Gallery& gallery) -> std::vector<const ui::Control*>
    {
        std::vector<const ui::Control*> values;
        for (const auto& row : gallery.rows->children())
        {
            if (const auto* value = gallery.tree->find(std::format("{}/{}/Value", rowsPath, row->name())))
                values.push_back(value);
        }
        return values;
    }

    // The wheel over the ScrollContainer scrolls it down by steps and back up; Tab then goes from row to row to the
    // first row below the fold, which the container scrolls into view
    void addScrollSteps()
    {
        wait(); // The script fills the list in its first update
        then([](Step& current) -> std::expected<void, std::string> {
            auto& scroll = *current.gallery.scroll;
            if (scroll.scrollOffset().y != 0.0f || scroll.maxScrollOffset().y <= 0.0f)
                return std::unexpected{ std::format("the settings start at the offset {} of at most {}, not at 0 of a content that overflows",
                    scroll.scrollOffset().y, scroll.maxScrollOffset().y) };
            if (const auto count = rowValues(current.gallery).size(); count != 40)
                return std::unexpected{ std::format("the settings hold {} rows with a value, not 40", count) };
            // Over the rows' labels, which take no pointer, so the container gets the wheel
            const auto& viewport = scroll.childClip();
            const math::Float2 over{ viewport.left() + 24.0f, viewport.top() + viewport.size.y * 0.5f };
            current.input.apply(platform::CursorEvent{ over.x, over.y });
            current.input.apply(platform::ScrollEvent{ 0.0, -1.0 }); // Towards the user: down
            return {};
        });
        wait();
        then([this](Step& current) -> std::expected<void, std::string> {
            m_wheelStep = current.gallery.scroll->scrollOffset().y;
            if (m_wheelStep <= 0.0f)
                return std::unexpected{ std::format("a wheel step down over the settings left them at the offset {}", m_wheelStep) };
            current.input.apply(platform::ScrollEvent{ 0.0, -2.0 });
            return {};
        });
        wait();
        then([this](Step& current) -> std::expected<void, std::string> {
            const auto offset = current.gallery.scroll->scrollOffset().y;
            if (std::abs(offset - 3.0f * m_wheelStep) > offsetEpsilon)
                return std::unexpected{ std::format("three wheel steps down scrolled the settings to {}, not three steps of {}", offset, m_wheelStep) };
            current.input.apply(platform::ScrollEvent{ 0.0, 3.0 }); // Away from the user: up
            return {};
        });
        wait();
        then([this](Step& current) -> std::expected<void, std::string> {
            if (const auto offset = current.gallery.scroll->scrollOffset().y; offset != 0.0f)
                return std::unexpected{ std::format("three wheel steps up left the settings at the offset {}, not 0", offset) };
            // The first row below the fold at the offset 0
            const auto& viewport = current.gallery.scroll->childClip();
            const auto values = rowValues(current.gallery);
            const auto below = std::ranges::find_if(values, [&](const ui::Control* value) { return value->rect().bottom() > viewport.bottom(); });
            if (below == values.end())
                return std::unexpected{ "no row of the settings is below the fold" };
            m_belowFold = static_cast<std::size_t>(below - values.begin());
            return {};
        });
        // Tab until a row below the fold has the focus: from no focus Tab goes to the first row
        m_steps.push_back([this](Step& current) -> StepResult {
            if (m_tabHeld)
            {
                current.input.apply(release(platform::Key::Tab));
                m_tabHeld = false;
                return false;
            }
            const auto values = rowValues(current.gallery);
            const auto focused = std::ranges::find(values, current.gallery.tree->focused());
            if (focused != values.end() && static_cast<std::size_t>(focused - values.begin()) >= m_belowFold)
                return true;
            current.input.apply(press(platform::Key::Tab));
            m_tabHeld = true;
            return false;
        });
        wait(); // A nested container may take a second frame to follow the focus
        then([](Step& current) -> std::expected<void, std::string> {
            const auto* focused = current.gallery.tree->focused();
            const auto offset = current.gallery.scroll->scrollOffset().y;
            if (!focused || offset <= 0.0f)
                return std::unexpected{ std::format("Tab to a row below the fold left the settings at the offset {}", offset) };
            if (!contains(current.gallery.scroll->childClip(), focused->rect()))
                return std::unexpected{ std::format("the row '{}' that Tab focused is not inside the settings' viewport at the offset {}", focused->parent() ? focused->parent()->name() : focused->name(), offset) };
            return {};
        });
    }

    // A click into the Name field, typed characters with a W, Backspace, Ctrl+A, Ctrl+C, End, Ctrl+V and Enter, then
    // Escape and a W the script sees
    void addNameSteps()
    {
        click([](Step& current) -> std::expected<math::Float2, std::string> { return center(current.gallery.name->rect()); });
        wait();
        then([](Step& current) -> std::expected<void, std::string> {
            if (current.gallery.tree->focused() != current.gallery.name || !current.frame.canvasTextFocus)
                return std::unexpected{ "a click into the Name field did not give it the text focus" };
            // Shift+W types a W, as the platform delivers it: the key and its character
            current.input.apply(press(platform::Key::LeftShift));
            current.input.apply(press(platform::Key::W));
            for (const char32_t codepoint : typedText)
                current.input.apply(platform::CharEvent{ codepoint });
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::W));
            current.input.apply(release(platform::Key::LeftShift));
            current.input.apply(press(platform::Key::Backspace));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::Backspace));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            if (current.gallery.name->text() != typedName)
                return std::unexpected{ std::format("typing and Backspace left the Name field's text '{}', not '{}'", current.gallery.name->text(), typedName) };
            current.input.apply(press(platform::Key::LeftControl));
            current.input.apply(press(platform::Key::A));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::A));
            current.input.apply(press(platform::Key::C));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::C));
            current.input.apply(release(platform::Key::LeftControl));
            current.input.apply(press(platform::Key::End));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::End));
            const auto [start, end] = current.gallery.name->selection();
            if (start != end || current.gallery.name->caret() != typedName.size())
                return std::unexpected{ std::format("End left the selection {}..{} and the caret at {}, not the caret at the end", start, end, current.gallery.name->caret()) };
            current.input.apply(press(platform::Key::LeftControl));
            current.input.apply(press(platform::Key::V));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::V));
            current.input.apply(release(platform::Key::LeftControl));
            current.input.apply(press(platform::Key::Enter));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::Enter));
            return {};
        });
        wait();
        then([this](Step& current) -> std::expected<void, std::string> {
            if (current.gallery.name->text() != submittedName)
                return std::unexpected{ std::format("Ctrl+V left the Name field's text '{}', not '{}': the copy did not come back from the clipboard",
                    current.gallery.name->text(), submittedName) };
            if (m_submitted.size() != 1)
                return std::unexpected{ std::format("Enter in the Name field sent {} ControlTextSubmitted events, not one", m_submitted.size()) };
            const auto& submitted = m_submitted.front();
            if (submitted.canvas != m_canvas || submitted.path != namePath || submitted.control != current.gallery.name->id() || submitted.text != submittedName)
                return std::unexpected{ std::format("the ControlTextSubmitted names '{}' with the text '{}', not '{}' with '{}'", submitted.path, submitted.text, namePath, submittedName) };
            if (const auto expected = std::format("Name: {} | W presses: 0", submittedName); current.gallery.status->text() != expected)
                return std::unexpected{ std::format("the Status shows '{}', not '{}': the W typed into the Name field reached the script, or the submit did not",
                    current.gallery.status->text(), expected) };
            if (current.gallery.tree->focused() != current.gallery.name)
                return std::unexpected{ "Enter took the focus from the Name field" };
            current.input.apply(press(platform::Key::Escape));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::Escape));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            if (current.gallery.tree->focused() || current.frame.canvasTextFocus)
                return std::unexpected{ "Escape did not drop the Name field's text focus" };
            current.input.apply(press(platform::Key::W));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::W));
            return {};
        });
        wait();
        then([](Step& current) -> std::expected<void, std::string> {
            if (const auto expected = std::format("Name: {} | W presses: 1", submittedName); current.gallery.status->text() != expected)
                return std::unexpected{ std::format("after Escape a W shows '{}' in the Status, not '{}': the script doesn't see the keys again",
                    current.gallery.status->text(), expected) };
            return {};
        });
    }

    // A click on the first item, PageDown and Enter
    void addItemSteps()
    {
        click([](Step& current) -> std::expected<math::Float2, std::string> {
            const auto& items = *current.gallery.items;
            if (items.items().size() != galleryItemCount)
                return std::unexpected{ std::format("the Items list holds {} items, not the script's {}", items.items().size(), galleryItemCount) };
            const auto& rows = items.childClip();
            const math::Float2 at{ rows.left() + 24.0f, rows.top() + 2.0f };
            if (items.itemAt(at) != 0)
                return std::unexpected{ std::format("the Items list's first row is not at ({}, {})", at.x, at.y) };
            return at;
        });
        wait();
        then([](Step& current) -> std::expected<void, std::string> {
            if (current.gallery.items->selected() != 0 || current.gallery.tree->focused() != current.gallery.items)
                return std::unexpected{ std::format("a click on the first item selected {} and focused '{}'", current.gallery.items->selected(),
                    current.gallery.tree->focused() ? current.gallery.tree->focused()->name() : std::string{ "nothing" }) };
            current.input.apply(press(platform::Key::PageDown));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::PageDown));
            return {};
        });
        then([this](Step& current) -> std::expected<void, std::string> {
            const auto& items = *current.gallery.items;
            m_paged = items.selected();
            const auto [first, end] = items.visibleRows(); // [first, end)
            if (m_paged <= 0 || m_paged < first || m_paged >= end)
                return std::unexpected{ std::format("PageDown selected {}, which is not a later row in view ({} to {})", m_paged, first, end - 1) };
            current.input.apply(press(platform::Key::Enter));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::Enter));
            return {};
        });
        wait();
        then([this](Step& current) -> std::expected<void, std::string> {
            if (m_activated.size() != 1)
                return std::unexpected{ std::format("Enter on the Items list sent {} ControlItemActivated events, not one", m_activated.size()) };
            const auto& activated = m_activated.front();
            if (activated.canvas != m_canvas || activated.path != itemsPath || activated.index != m_paged)
                return std::unexpected{ std::format("the ControlItemActivated names '{}' and the item {}, not '{}' and {}", activated.path, activated.index, itemsPath, m_paged) };
            if (const auto expected = std::format("Item: Item {:05} | W presses: 1", m_paged + 1); current.gallery.status->text() != expected)
                return std::unexpected{ std::format("the Status shows '{}', not '{}'", current.gallery.status->text(), expected) };
            return {};
        });
    }

    // Shift+Tab back to Quality, Space opens its list, Down and Enter pick the next option; Space opens it again for the
    // last frame
    void addQualitySteps()
    {
        then([](Step& current) -> std::expected<void, std::string> {
            if (current.gallery.quality->selected() != documentQuality)
                return std::unexpected{ std::format("the Quality starts at {}, not the document's {}", current.gallery.quality->selected(), documentQuality) };
            current.input.apply(press(platform::Key::LeftShift));
            current.input.apply(press(platform::Key::Tab));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            current.input.apply(release(platform::Key::Tab));
            current.input.apply(release(platform::Key::LeftShift));
            return {};
        });
        then([](Step& current) -> std::expected<void, std::string> {
            if (current.gallery.tree->focused() != current.gallery.quality)
                return std::unexpected{ "Shift+Tab from the Items list did not focus the Quality" };
            return {};
        });
        tap(platform::Key::Space);
        then([](Step& current) -> std::expected<void, std::string> {
            const auto& quality = *current.gallery.quality;
            if (!quality.popup().isOpen() || current.gallery.tree->focused() != &quality.list())
                return std::unexpected{ "Space on the focused Quality did not open its list with the focus in it" };
            return {};
        });
        tap(platform::Key::Down);
        tap(platform::Key::Enter);
        wait();
        then([this](Step& current) -> std::expected<void, std::string> {
            const auto& quality = *current.gallery.quality;
            if (quality.popup().isOpen())
                return std::unexpected{ "Enter in the Quality's list left it open" };
            if (quality.selected() != pickedQuality)
                return std::unexpected{ std::format("Down and Enter picked the option {}, not {}", quality.selected(), pickedQuality) };
            std::vector<ControlValueChanged> picks;
            std::ranges::copy_if(m_valueChanges, std::back_inserter(picks), [](const ControlValueChanged& changed) { return changed.path.starts_with(qualityPath); });
            if (picks.size() != 1 || picks.front().path != qualityPath || picks.front().value != static_cast<float>(pickedQuality) || picks.front().canvas != m_canvas)
                return std::unexpected{ std::format("the pick sent {} ControlValueChanged events of the Quality or its parts, not one of '{}' with {}", picks.size(), qualityPath, pickedQuality) };
            if (const auto expected = std::format("Quality: {} | W presses: 1", pickedQualityText); current.gallery.status->text() != expected)
                return std::unexpected{ std::format("the Status shows '{}', not '{}'", current.gallery.status->text(), expected) };
            if (current.gallery.tree->focused() != &quality)
                return std::unexpected{ "the pick did not give the focus back to the Quality" };
            return {};
        });
        // The last frame shows the list open
        tap(platform::Key::Space);
        wait();
        then([this](Step& current) -> std::expected<void, std::string> {
            if (!current.gallery.quality->popup().isOpen())
                return std::unexpected{ "Space did not open the Quality's list again" };
            auto pixels = current.frame.engine.readView(controlsViewName);
            if (!pixels)
                return std::unexpected{ describe(pixels.error()) };
            m_lastFrame = std::move(*pixels);
            return {};
        });
    }

    std::vector<std::string>& m_errors;
    std::vector<StepFunction> m_steps;
    platform::InputState* m_input{ nullptr };
    std::size_t m_next{ 0 };      // The step to run
    std::uint32_t m_repeats{ 0 }; // The frames the step ran without finishing
    std::uint32_t m_frame{ 0 };
    bool m_failed{ false };
    world::Entity m_canvas;
    float m_wheelStep{ 0.0f };    // The settings' offset after one wheel step
    std::size_t m_belowFold{ 0 }; // The first row below the fold at the offset 0
    bool m_tabHeld{ false };
    std::int32_t m_paged{ -1 };                    // The item PageDown selected
    Pixels m_lastFrame;                            // The last step's frame, the list open
    std::vector<ControlTextSubmitted> m_submitted; // Every one the world's scripts could read so far
    std::vector<ControlItemActivated> m_activated;
    std::vector<ControlValueChanged> m_valueChanges;
};
}

auto runControls([[maybe_unused]] const Options& options) -> int
{
#ifdef AEGIS_TEST_EXAMPLES
    std::vector<std::string> errors;
    Pixels lastFrame;
    {
        auto shell = std::make_unique<ControlsShell>(errors);
        auto* controls = shell.get();
        auto engine = createTestEngine({
            .title = "aegis-test",
            .width = controlsExtent.x,
            .height = controlsExtent.y,
            .headless = true,
            .frames = controls->plannedFrames(),
            .waitForStartupAssets = true,
            .pipelineCache = false,
        });
        if (!engine)
        {
            std::println(stderr, "--controls: failed to create the engine: {}", describe(engine.error()));
            return 1;
        }
        // The game with its types, systems and onStartup, as the launcher starts it
        const auto game = aegis::launch::gameModule();
        const auto started = (*engine)->start({
            .game = &game,
            .createShell = [&shell](Engine&) { return std::move(shell); },
            .scene = controlsSceneFile,
        });
        if (!started)
        {
            std::println(stderr, "--controls: {}", describe(started.error()));
            return 1;
        }
        if ((*engine)->run() != exitSuccess)
            errors.push_back("the engine's run failed (see the log)");
        else if (errors.empty() && !controls->finished())
            errors.push_back("the run ended before the check's last step");
        lastFrame = controls->lastFrame();
    }
    for (const auto& error : errors)
        std::println(stderr, "--controls: {}", error);
    if (!errors.empty())
        return 1;
    std::println("--controls: the wheel and Tab scrolled the settings, a click, typing, Backspace, Ctrl+A/C/V, End and Enter submitted the "
                 "Name field with its W kept from the script, PageDown and Enter activated an item, and Space, Down and Enter picked a quality");

    int exitCode{ 0 };
    if (!options.screenshot.empty())
    {
        if (auto saved = savePng(options.screenshot, lastFrame, controlsExtent); !saved)
        {
            std::println(stderr, "--controls: {}", saved.error());
            exitCode = 1;
        }
    }
    if (!options.compare.empty())
    {
        if (auto matched = compareToReference(options, lastFrame, controlsExtent); !matched)
        {
            std::println(stderr, "--controls: the frame with the dropdown open: {}", matched.error());
            exitCode = 1;
        }
        else
            std::println("--controls: the frame with the dropdown open matches '{}'", options.compare);
    }
    return exitCode;
#else
    std::println(stderr, "--controls: aegis-test was built without the Examples game (the samples are not checked out)");
    return 1;
#endif
}
}
