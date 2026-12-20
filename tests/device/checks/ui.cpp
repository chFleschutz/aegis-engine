module;
#include <cstdio>

module aegis.test;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.engine;
import aegis.math;
import aegis.platform;
import aegis.render_passes;
import aegis.serialize;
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
constexpr std::string_view uiViewName{ "Ui" };
// The entity of the scene that holds the canvas
constexpr std::string_view canvasEntityName{ "UI" };
// The second document, which the canvas's field switches to
constexpr std::string_view altDocumentFile{ "ui/test_alt.ui" };

// The frames the shell acts in (its onFrame, which reads the frame before), in order
constexpr std::uint32_t pressFrame{ 2 };     // Reads the canvas, then presses the primary button over 'Panel/Press'
constexpr std::uint32_t releaseFrame{ 3 };   // Releases it there: the canvas system emits a ControlPressed
constexpr std::uint32_t countedFrame{ 6 };   // Reads the count the script wrote, then sees one ControlPressed
constexpr std::uint32_t shownFrame{ 7 };     // Reads the canvas shown, then hides it
constexpr std::uint32_t hiddenFrame{ 10 };   // Reads it hidden, shows it, changes a label and hot-reloads the document
constexpr std::uint32_t reloadedFrame{ 11 }; // Checks the reload rebuilt the tree, then switches the document field
constexpr std::uint32_t switchedFrame{ 14 }; // Reads the other document
// The platform's input, which a headless check applies as events (Engine::headlessInput), on a text-taking control
constexpr std::uint32_t probeFrame{ 15 };  // Adds the control to the canvas's tree and gives it the focus
constexpr std::uint32_t typeFrame{ 16 };   // Sees the text focus, then moves the cursor onto it, types and holds W
constexpr std::uint32_t pasteFrame{ 17 };  // Reads what it got and what the game no longer sees, then presses Ctrl+V
constexpr std::uint32_t pastedFrame{ 18 }; // Reads the paste of what the control copied, then drops the focus
constexpr std::uint32_t freeFrame{ 19 };   // Sees no text focus, the game's W again and the control's world event
constexpr std::uint32_t uiFrames{ freeFrame + 1 };
// What the check types: two characters, three bytes of UTF-8
constexpr std::string_view typedText{ "h\xC3\xA9" };
constexpr std::string_view probeName{ "Probe" };
constexpr ui::ControlId probeId{ 0x7E57'0000'0000'0001 }; // No document's control has it

// A pixel differs from another when a channel differs by more than this (of 255)
constexpr int pixelDifference{ 24 };
// Two frames of the same scene agree where the canvas is not when no channel differs by more than this on average
constexpr double sceneNoise{ 2.0 };
// Text must change at least this share of its label's pixels
constexpr double textCoverage{ 0.02 };
// A style box must change at least this share of its control's pixels
constexpr double boxCoverage{ 0.8 };
// The count's new text must change at least this share of its label's pixels
constexpr double countCoverage{ 0.01 };

using Pixels = std::vector<std::byte>;

// What the readback of a view holds, for its rectangle checks.
struct Image
{
    const Pixels* pixels;
    rhi::Extent2D extent;

    [[nodiscard]] auto channel(std::uint32_t x, std::uint32_t y, std::uint32_t c) const -> int
    {
        return std::to_integer<int>((*pixels)[(static_cast<std::size_t>(y) * extent.x + x) * 4 + c]);
    }
};

// The pixels of 'rect' (clamped to the image), as whole pixel coordinates
struct PixelRect
{
    std::uint32_t x0, y0, x1, y1;
};

auto pixelRect(const ui::Rect& rect, rhi::Extent2D extent) -> PixelRect
{
    const auto clampTo = [](float value, std::uint32_t size) { return static_cast<std::uint32_t>(std::clamp(value, 0.0f, static_cast<float>(size))); };
    return { clampTo(std::ceil(rect.position.x), extent.x), clampTo(std::ceil(rect.position.y), extent.y),
        clampTo(std::floor(rect.position.x + rect.size.x), extent.x), clampTo(std::floor(rect.position.y + rect.size.y), extent.y) };
}

// The share of the pixels of 'rect' in which 'a' and 'b' differ (pixelDifference)
auto changedShare(const Image& a, const Image& b, const ui::Rect& rect) -> double
{
    const auto r = pixelRect(rect, a.extent);
    std::size_t changed{ 0 };
    std::size_t total{ 0 };
    for (auto y = r.y0; y < r.y1; ++y)
    {
        for (auto x = r.x0; x < r.x1; ++x)
        {
            int largest{ 0 };
            for (std::uint32_t c = 0; c < 3; ++c)
                largest = std::max(largest, std::abs(a.channel(x, y, c) - b.channel(x, y, c)));
            changed += largest > pixelDifference ? 1 : 0;
            ++total;
        }
    }
    return total == 0 ? 0.0 : static_cast<double>(changed) / static_cast<double>(total);
}

// The mean channel difference of 'a' and 'b' over 'rect'
auto meanDifference(const Image& a, const Image& b, const ui::Rect& rect) -> double
{
    const auto r = pixelRect(rect, a.extent);
    double sum{ 0.0 };
    std::size_t count{ 0 };
    for (auto y = r.y0; y < r.y1; ++y)
    {
        for (auto x = r.x0; x < r.x1; ++x)
        {
            for (std::uint32_t c = 0; c < 3; ++c)
                sum += std::abs(a.channel(x, y, c) - b.channel(x, y, c));
            count += 3;
        }
    }
    return count == 0 ? 0.0 : sum / static_cast<double>(count);
}

auto findByName(world::Registry& registry, std::string_view name) -> world::Entity
{
    for (auto&& [entity, entityName] : registry.view<Name>().each())
    {
        if (entityName.name == name)
            return world::Entity{ entity };
    }
    return {};
}

// A control that takes text as a text field does, for the check's typing: it keeps what it got, hands its whole text to
// the clipboard as it is typed, and says so with a TextChanged. It overrides only the hooks that carry no pointer
// position, key or wheel.
class TypingProbe final : public ui::Control
{
public:
    TypingProbe()
    {
        setMouseFilter(ui::MouseFilter::Stop);
        setFocusMode(ui::FocusMode::All);
    }

    std::string entered;
    std::string pasteGot;

    [[nodiscard]] auto takesText() const -> bool override { return true; }

protected:
    void textEntered(std::string_view text, ui::InputResponse& response) override
    {
        entered += text;
        response.clipboard = entered;
        emit(response, ui::ControlEventKind::TextChanged, entered);
    }
    void pasted(std::string_view text, ui::InputResponse& /*response*/) override { pasteGot += text; }
};

// Plays the UI scene into a view of its own and reads it back: a synthetic click on its Button, which the scene's
// PressCounter script counts into a Label, the canvas shown and hidden, its document hot-reloaded, then switched to
// another document. Then the platform's input as a headless check applies it: a cursor, typed text and Ctrl+V reach a
// text-taking control, whose text focus hides the keys from the game and is reported to the shell, and what it copied
// is pasted back.
class UiShell final : public Shell
{
public:
    explicit UiShell(std::vector<std::string>& errors) :
        m_errors{ errors }
    {
    }

    auto onStartup(Engine& /*engine*/, ShellReply& first) -> std::expected<void, EngineError> override
    {
        first.renderViews = currentViews();
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        frame.update(frame.world, world::UpdateMode::Play);
        // The events of the update before last, which every safe point sees once
        for (const auto& pressed : frame.world.registry().events().read<ControlPressed>())
            m_presses.push_back(pressed);
        for (const auto& changed : frame.world.registry().events().read<ControlTextChanged>())
            m_textChanges.push_back(changed);
        if (!m_failed)
        {
            if (auto stepped = step(frame); !stepped)
            {
                m_errors.push_back(std::move(stepped.error()));
                m_failed = true;
            }
        }
        ++m_frame;
        frame.reply.renderViews = currentViews();
        // The view has the offscreen target's extent, so the headless cursor is in its pixels; none until one is placed
        frame.reply.gameCursor = frame.engine.windowCursor();
    }

private:
    [[nodiscard]] static auto currentViews() -> std::vector<RenderView>
    {
        return { RenderView{ .name = std::string{ uiViewName }, .extent = uiExtent } };
    }

    auto step(FrameContext& frame) -> std::expected<void, std::string>
    {
        if (m_frame == 0)
        {
            // Frames that follow one another must agree where no canvas draws: no jitter
            if (auto disabled = disableTemporalAa(frame.frameGraph); !disabled)
                return disabled;
        }
        if (m_frame != pressFrame && m_frame != releaseFrame && m_frame != countedFrame && m_frame != shownFrame && m_frame != hiddenFrame && m_frame != reloadedFrame && m_frame != switchedFrame && m_frame < probeFrame)
            return {};

        auto& registry = frame.world.registry();
        const auto entity = findByName(registry, canvasEntityName);
        if (!entity || !registry.has<UiCanvas>(entity))
            return std::unexpected{ std::format("the scene has no entity '{}' with a UiCanvas", canvasEntityName) };
        auto& canvas = registry.get<UiCanvas>(entity);
        auto* tree = canvas.tree();
        if (!tree)
            return std::unexpected{ std::format("frame {}: the canvas has no control tree (its document is {})", m_frame,
                canvas.document.state() == assets::AssetState::Failed ? "failed" : "pending") };

        if (m_frame == pressFrame)
        {
            auto pixels = frame.engine.readView(uiViewName);
            if (!pixels)
                return std::unexpected{ describe(pixels.error()) };
            m_beforePress = std::move(*pixels);
            const auto* press = tree->find("Panel/Press");
            const auto* count = tree->find<ui::Label>("Panel/Count");
            if (!press || !count)
                return std::unexpected{ "the canvas's tree lacks the Button 'Panel/Press' or the Label 'Panel/Count'" };
            m_countText = count->text(); // The document's
            m_countRect = count->rect();
            const auto& rect = press->rect();
            m_pressAt = rect.position + rect.size * 0.5f;
            // The view is the game's, and the tree is laid out at its extent: the cursor is in both their pixels
            frame.engine.feedCanvasInput({ .cursor = m_pressAt, .primaryDown = true, .primaryPressed = true });
            m_canvas = entity;
        }
        else if (m_frame == releaseFrame)
            frame.engine.feedCanvasInput({ .cursor = m_pressAt, .primaryReleased = true });
        else if (m_frame == countedFrame)
        {
            if (m_presses.size() != 1)
                return std::unexpected{ std::format("the click caused {} ControlPressed events, not one", m_presses.size()) };
            const auto& pressed = m_presses.front();
            if (pressed.canvas != m_canvas || pressed.path != "Panel/Press" || pressed.control != tree->find("Panel/Press")->id())
                return std::unexpected{ std::format("the ControlPressed names the control '{}' of another canvas or another control", pressed.path) };
            const auto* count = tree->find<ui::Label>("Panel/Count");
            if (!count || count->text() != "Pressed: 1")
                return std::unexpected{ std::format("after the click 'Panel/Count' shows '{}', not the PressCounter script's 'Pressed: 1'",
                    count ? count->text() : std::string{ "(none)" }) };
            auto pixels = frame.engine.readView(uiViewName);
            if (!pixels)
                return std::unexpected{ describe(pixels.error()) };
            const Image counted{ &*pixels, uiExtent };
            const Image before{ &m_beforePress, uiExtent };
            if (const auto share = changedShare(counted, before, m_countRect); share < countCoverage)
                return std::unexpected{ std::format("the count's new text changed only {:.1f}% of its label's pixels", share * 100.0) };
        }
        else if (m_frame == shownFrame)
        {
            auto pixels = frame.engine.readView(uiViewName);
            if (!pixels)
                return std::unexpected{ describe(pixels.error()) };
            m_shown = std::move(*pixels);
            const auto* title = tree->find("Panel/Title");
            const auto* press = tree->find("Panel/Press");
            if (!title || !press || !tree->find("Panel/Count"))
                return std::unexpected{ "the canvas's tree lacks 'Panel/Title', 'Panel/Press' or 'Panel/Count'" };
            m_titleRect = title->rect();
            m_pressRect = press->rect();
            canvas.visible = false;
        }
        else if (m_frame == hiddenFrame)
        {
            auto pixels = frame.engine.readView(uiViewName);
            if (!pixels)
                return std::unexpected{ describe(pixels.error()) };
            m_hidden = std::move(*pixels);
            if (auto checked = checkShown(); !checked)
                return checked;

            // A change at run time, which the hot reload must drop
            canvas.visible = true;
            auto* count = tree->find<ui::Label>("Panel/Count");
            if (!count)
                return std::unexpected{ "'Panel/Count' is no Label" };
            count->setText("Changed at run time");
            const auto* entry = frame.assets.store().find(canvas.document.id());
            if (!entry)
                return std::unexpected{ "the canvas's document is not in the asset store" };
            const auto reloaded = frame.assets.reload(assets::SourceChanges{ .changed = { assets::SourceFile{ .root = entry->root, .path = entry->path } } });
            if (!std::ranges::contains(reloaded.reloaded, canvas.document.id()))
                return std::unexpected{ "the hot reload did not reload the canvas's document" };
        }
        else if (m_frame == reloadedFrame)
        {
            const auto* count = tree->find<ui::Label>("Panel/Count");
            if (!count || count->text() != m_countText)
                return std::unexpected{ std::format("after the hot reload 'Panel/Count' shows '{}', not the document's '{}': the tree was not rebuilt",
                    count ? count->text() : std::string{ "(none)" }, m_countText) };
            const auto alt = frame.assets.find(altDocumentFile);
            if (!alt)
                return std::unexpected{ std::format("'{}' is not in the sample project", altDocumentFile) };
            // By its ID alone, as a script or the editor sets it: the canvas system requests it
            canvas.document = assets::AssetRef<serialize::UiDocument>{ *alt };
        }
        else if (m_frame == switchedFrame)
        {
            if (tree->find("Panel/Title") || !tree->find("Banner/Message"))
                return std::unexpected{ "after the document field changed, the tree is not the other document's" };
            auto pixels = frame.engine.readView(uiViewName);
            if (!pixels)
                return std::unexpected{ describe(pixels.error()) };
            const Image switched{ &*pixels, uiExtent };
            const Image hidden{ &m_hidden, uiExtent };
            const auto& banner = tree->find("Banner")->rect();
            if (const auto share = changedShare(switched, hidden, banner); share < boxCoverage)
                return std::unexpected{ std::format("the other document's 'Banner' changed only {:.0f}% of its pixels", share * 100.0) };
            if (const auto noise = meanDifference(switched, hidden, m_titleRect); noise > sceneNoise)
                return std::unexpected{ std::format("the first document's title still shows after the switch (mean difference {:.1f})", noise) };
        }
        else if (m_frame >= probeFrame)
            return stepTyping(frame, *tree, entity);
        return {};
    }

    // The frames from probeFrame on: the headless input's events on a text-taking control of 'tree', the tree of the
    // canvas of 'entity'
    auto stepTyping(FrameContext& frame, ui::ControlTree& tree, world::Entity entity) -> std::expected<void, std::string>
    {
        using platform::Key;
        using platform::KeyAction;
        auto* input = frame.engine.headlessInput();
        if (!input)
            return std::unexpected{ "the engine has no headless input" };
        if (m_frame == probeFrame)
        {
            if (frame.canvasTextFocus)
                return std::unexpected{ "the shell's frame reports a text focus before any control takes text" };
            if (frame.engine.windowCursor())
                return std::unexpected{ "the headless run has a cursor before the check placed one" };
            auto& probe = tree.root().emplaceChild<TypingProbe>();
            probe.setName(std::string{ probeName });
            probe.setId(probeId); // A control event finds its control, and so its path, by the ID
            probe.setOffsets({ 8.0f, 8.0f, 72.0f, 72.0f });
            tree.setFocus(&probe);
            return {};
        }

        auto* probe = tree.find<TypingProbe>(probeName);
        if (!probe)
            return std::unexpected{ std::format("frame {}: the canvas's tree lost the check's '{}'", m_frame, probeName) };
        if (m_frame == typeFrame)
        {
            // The frame before routed with the focus on the probe, and laid it out
            if (!frame.canvasTextFocus)
                return std::unexpected{ "the shell's frame reports no text focus the frame after a text-taking control took the focus" };
            const auto center = probe->rect().position + probe->rect().size * 0.5f;
            input->beginFrame();
            input->apply(platform::CursorEvent{ center.x, center.y });
            for (const char32_t codepoint : { U'h', U'\u00E9' })
                input->apply(platform::CharEvent{ codepoint });
            input->apply(platform::KeyEvent{ Key::W, KeyAction::Press });
            if (frame.engine.windowCursor() != std::optional{ center })
                return std::unexpected{ std::format("the headless cursor placed at ({}, {}) is not the engine's window cursor", center.x, center.y) };
        }
        else if (m_frame == pasteFrame)
        {
            if (probe->entered != typedText)
                return std::unexpected{ std::format("the control with the text focus got the text '{}', not the typed '{}'", probe->entered, typedText) };
            if (!probe->isHovered())
                return std::unexpected{ "the headless cursor over the control does not hover it" };
            // The canvases' text capture, as the scripts read the input in the update that routed it
            if (!input->textCaptured() || input->keyDown(Key::W) || !input->text().empty() || input->keyboardCaptured())
                return std::unexpected{ std::format("with the text focus the game still reads the typing (text captured {}, W down {}, text '{}', keyboard captured {})",
                    input->textCaptured(), input->keyDown(Key::W), input->text(), input->keyboardCaptured()) };
            if (!frame.canvasTextFocus)
                return std::unexpected{ "the shell's frame reports no text focus while the control types" };
            input->beginFrame();
            input->apply(platform::KeyEvent{ Key::LeftControl, KeyAction::Press });
            input->apply(platform::KeyEvent{ Key::V, KeyAction::Press });
        }
        else if (m_frame == pastedFrame)
        {
            // What the control handed to the clipboard as it was typed in, read back by Ctrl+V: the headless clipboard
            if (probe->pasteGot != typedText)
                return std::unexpected{ std::format("Ctrl+V pasted '{}', not the '{}' the control copied", probe->pasteGot, typedText) };
            if (probe->entered != typedText)
                return std::unexpected{ std::format("Ctrl+V typed into the control: its text is '{}'", probe->entered) };
            input->beginFrame();
            input->apply(platform::KeyEvent{ Key::V, KeyAction::Release });
            input->apply(platform::KeyEvent{ Key::LeftControl, KeyAction::Release });
            tree.setFocus(nullptr);
        }
        else if (m_frame == freeFrame)
        {
            if (frame.canvasTextFocus)
                return std::unexpected{ "the shell's frame still reports a text focus the frame after the focus was dropped" };
            if (input->textCaptured() || !input->keyDown(Key::W))
                return std::unexpected{ std::format("without the text focus the game does not read its keys again (text captured {}, W down {})",
                    input->textCaptured(), input->keyDown(Key::W)) };
            if (m_textChanges.size() != 1)
                return std::unexpected{ std::format("the typing caused {} ControlTextChanged events, not one", m_textChanges.size()) };
            const auto& changed = m_textChanges.front();
            if (changed.canvas != entity || changed.control != probeId || changed.path != probeName || changed.text != typedText)
                return std::unexpected{ std::format("the ControlTextChanged names '{}' with the text '{}', not '{}' with '{}'", changed.path, changed.text, probeName, typedText) };
        }
        return {};
    }

    // The shown canvas against the hidden one: the title's text and the button's style box where the layout put them,
    // and nothing where no control is.
    auto checkShown() const -> std::expected<void, std::string>
    {
        const Image shown{ &m_shown, uiExtent };
        const Image hidden{ &m_hidden, uiExtent };
        if (const auto share = changedShare(shown, hidden, m_titleRect); share < textCoverage)
            return std::unexpected{ std::format("'Panel/Title' changed only {:.1f}% of its pixels: no text", share * 100.0) };
        if (const auto share = changedShare(shown, hidden, m_pressRect); share < boxCoverage)
            return std::unexpected{ std::format("'Panel/Press' changed only {:.0f}% of its pixels: no style box", share * 100.0) };
        // The bottom right corner, which no control of the document covers
        const ui::Rect empty{ .position = { static_cast<float>(uiExtent.x) * 0.75f, static_cast<float>(uiExtent.y) * 0.75f },
            .size = { static_cast<float>(uiExtent.x) * 0.25f, static_cast<float>(uiExtent.y) * 0.25f } };
        if (const auto noise = meanDifference(shown, hidden, empty); noise > sceneNoise)
            return std::unexpected{ std::format("the canvas changed the corner no control covers (mean difference {:.1f})", noise) };
        return {};
    }

    std::vector<std::string>& m_errors;
    std::uint32_t m_frame{ 0 };
    bool m_failed{ false };
    Pixels m_beforePress;
    Pixels m_shown;
    Pixels m_hidden;
    ui::Rect m_titleRect;
    ui::Rect m_pressRect;
    ui::Rect m_countRect;
    std::string m_countText; // The document's text of 'Panel/Count'
    math::Float2 m_pressAt;
    world::Entity m_canvas;
    std::vector<ControlPressed> m_presses;         // Every one the world's scripts could read so far
    std::vector<ControlTextChanged> m_textChanges; // The same of the text-taking control's events
};
}

auto runUi([[maybe_unused]] const Options& options) -> int
{
#ifdef AEGIS_TEST_EXAMPLES
    std::vector<std::string> errors;
    {
        auto engine = createTestEngine({
            .title = "aegis-test",
            .width = uiExtent.x,
            .height = uiExtent.y,
            .headless = true,
            .frames = uiFrames,
            .screenshot = options.screenshot,
            .waitForStartupAssets = true,
            .screenshotView = true,
            .pipelineCache = false,
        });
        if (!engine)
        {
            std::println(stderr, "--ui: failed to create the engine: {}", describe(engine.error()));
            return 1;
        }
        // The game with its types, systems and onStartup, as the launcher starts it
        const auto game = aegis::launch::gameModule();
        const auto started = (*engine)->start({
            .game = &game,
            .createShell = [&errors](Engine&) { return std::make_unique<UiShell>(errors); },
            .scene = uiSceneFile,
        });
        if (!started)
        {
            std::println(stderr, "--ui: {}", describe(started.error()));
            return 1;
        }
        if ((*engine)->run() != exitSuccess)
            errors.push_back("the engine's run failed (see the log)");
    }
    for (const auto& error : errors)
        std::println(stderr, "--ui: {}", error);
    if (!errors.empty())
        return 1;
    std::println("--ui: a click reached the canvas's script, and the canvas drew its document, hid, rebuilt on a hot reload and switched documents; "
                 "a headless cursor, typed text and Ctrl+V reached a control with the text focus, which hid the keys from the game");
    return 0;
#else
    std::println(stderr, "--ui: aegis-test was built without the Examples game (the samples are not checked out)");
    return 1;
#endif
}
}
