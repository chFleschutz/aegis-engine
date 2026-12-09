module;
#include <cstdio>

module aegis.test;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.engine;
import aegis.math;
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
constexpr std::uint32_t uiFrames{ switchedFrame + 1 };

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

// Plays the UI scene into a view of its own and reads it back: a synthetic click on its Button, which the scene's
// PressCounter script counts into a Label, the canvas shown and hidden, its document hot-reloaded, then switched to
// another document.
class UiShell final : public Shell
{
public:
    explicit UiShell(std::vector<std::string>& errors) :
        m_errors{ errors }
    {
    }

    [[nodiscard]] auto renderViews() const -> std::vector<RenderView> override
    {
        return { RenderView{ .name = std::string{ uiViewName }, .extent = uiExtent } };
    }

    void onFrame(FrameContext& frame) override
    {
        frame.update(frame.world, world::UpdateMode::Play);
        // The events of the update before last, which every safe point sees once
        for (const auto& pressed : frame.world.registry().events().read<ControlPressed>())
            m_presses.push_back(pressed);
        if (!m_failed)
        {
            if (auto stepped = step(frame); !stepped)
            {
                m_errors.push_back(std::move(stepped.error()));
                m_failed = true;
            }
        }
        ++m_frame;
    }

private:
    auto step(FrameContext& frame) -> std::expected<void, std::string>
    {
        if (m_frame == 0)
        {
            // Frames that follow one another must agree where no canvas draws: no jitter
            if (auto disabled = disableTemporalAa(frame.frameGraph); !disabled)
                return disabled;
        }
        if (m_frame != pressFrame && m_frame != releaseFrame && m_frame != countedFrame && m_frame != shownFrame && m_frame != hiddenFrame && m_frame != reloadedFrame && m_frame != switchedFrame)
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
                return std::unexpected{ std::move(pixels.error()) };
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
                return std::unexpected{ std::move(pixels.error()) };
            const Image counted{ &*pixels, uiExtent };
            const Image before{ &m_beforePress, uiExtent };
            if (const auto share = changedShare(counted, before, m_countRect); share < countCoverage)
                return std::unexpected{ std::format("the count's new text changed only {:.1f}% of its label's pixels", share * 100.0) };
        }
        else if (m_frame == shownFrame)
        {
            auto pixels = frame.engine.readView(uiViewName);
            if (!pixels)
                return std::unexpected{ std::move(pixels.error()) };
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
                return std::unexpected{ std::move(pixels.error()) };
            m_hidden = std::move(*pixels);
            if (auto checked = checkShown(); !checked)
                return checked;

            // A change at run time, which the hot reload must drop
            canvas.visible = true;
            auto* count = tree->find<ui::Label>("Panel/Count");
            if (!count)
                return std::unexpected{ "'Panel/Count' is no Label" };
            count->setText("Changed at run time");
            const auto* entry = frame.assets.database().find(canvas.document.id());
            if (!entry)
                return std::unexpected{ "the canvas's document is not in the asset database" };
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
                return std::unexpected{ std::move(pixels.error()) };
            const Image switched{ &*pixels, uiExtent };
            const Image hidden{ &m_hidden, uiExtent };
            const auto& banner = tree->find("Banner")->rect();
            if (const auto share = changedShare(switched, hidden, banner); share < boxCoverage)
                return std::unexpected{ std::format("the other document's 'Banner' changed only {:.0f}% of its pixels", share * 100.0) };
            if (const auto noise = meanDifference(switched, hidden, m_titleRect); noise > sceneNoise)
                return std::unexpected{ std::format("the first document's title still shows after the switch (mean difference {:.1f})", noise) };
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
    std::vector<ControlPressed> m_presses; // Every one the world's scripts could read so far
};
}

auto runUi([[maybe_unused]] const Options& options) -> int
{
#ifdef AEGIS_TEST_EXAMPLES
    std::vector<std::string> errors;
    {
        auto engine = Engine::create({
            .title = "aegis-test",
            .width = uiExtent.x,
            .height = uiExtent.y,
            .headless = true,
            .frames = uiFrames,
            .screenshot = options.screenshot,
            .screenshotView = true,
            .pipelineCache = false,
        });
        if (!engine)
        {
            std::println(stderr, "--ui: failed to create the engine: {}", describe(engine.error()));
            return 1;
        }
        // The game's types and systems, as the launcher sets them up
        const auto game = aegis::launch::gameModule();
        if (game.registerTypes)
        {
            if (auto registered = game.registerTypes((*engine)->types()); !registered)
            {
                std::println(stderr, "--ui: registering the {} game's types failed: {}", game.name, reflect::describe(registered.error()));
                return 1;
            }
        }
        if (game.setupWorld)
            (*engine)->setWorldSetup([&engine = **engine, setup = game.setupWorld](world::World& world) { setup(engine, world); });
        (*engine)->setShell(std::make_unique<UiShell>(errors));

        const auto scene = (*engine)->assets().find(uiSceneFile);
        if (!scene)
        {
            std::println(stderr, "--ui: '{}' is not in the sample project", uiSceneFile);
            return 1;
        }
        if (auto loaded = (*engine)->loadScene(*scene); !loaded)
        {
            std::println(stderr, "--ui: {}", describe(loaded.error()));
            return 1;
        }
        (*engine)->waitForAssets();
        if ((*engine)->run() != exitSuccess)
            errors.push_back("the engine's run failed (see the log)");
    }
    for (const auto& error : errors)
        std::println(stderr, "--ui: {}", error);
    if (!errors.empty())
        return 1;
    std::println("--ui: a click reached the canvas's script, and the canvas drew its document, hid, rebuilt on a hot reload and switched documents");
    return 0;
#else
    std::println(stderr, "--ui: aegis-test was built without the Examples game (the samples are not checked out)");
    return 1;
#endif
}
}
