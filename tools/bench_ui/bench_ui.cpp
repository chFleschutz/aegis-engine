// aegis.ui's per-frame cost on a tree of a few hundred controls, without a device: what CanvasFrameBuilder::build and
// the canvas pass do for one view each frame (aegis/engine/canvas_frames.cpp, aegis/ui/render/canvas_pass.cpp).
//
// The tree is 40 rows of a wrapped Label, a wrapped status Label whose text changes every frame, a Button, a CheckBox,
// a Slider, a ProgressBar showing its percentage (which changes every frame too) and an ellipsized Label, in the
// default theme with the engine content's Inter. Each frame lays the tree out at 1920 x 1080 (ControlTree::layout),
// draws it into a draw list (ControlTree::draw) and packs that into canvas quads (detail::packCanvasQuads); each phase
// is timed on its own and the median over the frames reported. The vertices are what the canvas pass draws for those
// quads. A further phase times theme property lookups alone: four per control, the kinds a control's draw makes.
//
// A last phase, on trees of their own, lays out and draws an ItemList of 100 items and one of 100,000, each 400 x 600
// units and scrolled to its middle: a virtualized list pays only for the rows in view, so the two should cost about
// the same.
//
// Timings depend on the build type and the machine: compare runs of one build on one machine. Release is what a game
// ships; Debug is -O0 and reports the code's shape more than its speed.
#include <cstdio>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.paths;
import aegis.ui;
import aegis.ui.render;

namespace math = aegis::math;
namespace ui = aegis::ui;

namespace
{
using Clock = std::chrono::steady_clock;

constexpr std::int32_t rowCount = 40;
constexpr math::Float2 viewSize{ 1920.0f, 1080.0f };

struct Options
{
    int frames = 600;
    int warmup = 60;
};

auto readInter() -> std::shared_ptr<ui::Font>
{
    std::ifstream file{ aegis::paths::content() / "fonts/Inter-Regular.ttf", std::ios::binary };
    if (!file)
        return nullptr;
    std::vector<std::byte> bytes;
    for (auto it = std::istreambuf_iterator<char>{ file }; it != std::istreambuf_iterator<char>{}; ++it)
        bytes.push_back(static_cast<std::byte>(*it));
    auto font = ui::Font::create(std::move(bytes));
    return font ? *std::move(font) : nullptr;
}

// The tree's controls the frames change, and all of them for the theme lookups
struct Bench
{
    ui::ControlTree tree;
    std::vector<ui::Label*> statusLabels;
    std::vector<ui::ProgressBar*> progressBars;
    std::vector<const ui::Control*> controls;
};

auto statusText(std::int32_t frame, std::int32_t row) -> std::string
{
    return std::format("Frame {}: row {} has {} entries waiting in its queue, the oldest of them for {} ms, and keeps the rest for later", frame,
        row, (frame * 7 + row) % 100, (frame * 13 + row * 5) % 1000);
}

void collect(const ui::Control& control, std::vector<const ui::Control*>& out)
{
    out.push_back(&control);
    for (const auto& child : control.children())
        collect(*child, out);
}

auto makeBench() -> std::unique_ptr<Bench>
{
    auto bench = std::make_unique<Bench>();
    auto& margin = bench->tree.root().emplaceChild<ui::Margin>();
    margin.setAnchors(ui::AnchorPreset::FullRect);
    margin.setMargins({ .left = 16.0f, .top = 16.0f, .right = 16.0f, .bottom = 16.0f });
    auto& column = margin.emplaceChild<ui::Column>();
    column.setSeparation(2.0f);

    constexpr ui::SizeFlags expand{ .expand = true };
    for (std::int32_t row = 0; row < rowCount; ++row)
    {
        auto& line = column.emplaceChild<ui::Row>();
        line.setSeparation(8.0f);

        auto& description = line.emplaceChild<ui::Label>(std::format("Row {}: a description long enough to wrap onto a second line at the width this "
                                                            "column gives it, as a settings panel's help text does",
            row));
        description.setWrap(true);
        description.setFontSize(12.0f);
        description.setHorizontalSizeFlags(expand);

        auto& status = line.emplaceChild<ui::Label>(statusText(0, row));
        status.setWrap(true);
        status.setFontSize(12.0f);
        status.setHorizontalSizeFlags(expand);
        bench->statusLabels.push_back(&status);

        line.emplaceChild<ui::Button>(std::format("Apply {}", row));
        line.emplaceChild<ui::CheckBox>("Enabled");

        auto& slider = line.emplaceChild<ui::Slider>();
        slider.setValue(static_cast<float>(row * 2));
        slider.setCustomMinimumSize({ 160.0f, 0.0f });

        auto& progress = line.emplaceChild<ui::ProgressBar>();
        progress.setShowPercentage(true);
        progress.setCustomMinimumSize({ 120.0f, 0.0f });
        bench->progressBars.push_back(&progress);

        auto& path = line.emplaceChild<ui::Label>("assets/models/environment/a_folder_with_a_long_name/another_one/the_model_itself.gltf");
        path.setEllipsis(true);
        path.setFontSize(12.0f);
        path.setCustomMinimumSize({ 180.0f, 0.0f });
    }
    collect(bench->tree.root(), bench->controls);
    return bench;
}

// What the frames change: the status labels' text and the progress bars' values
void advance(Bench& bench, std::int32_t frame)
{
    for (std::size_t i = 0; i < bench.statusLabels.size(); ++i)
    {
        const auto row = static_cast<std::int32_t>(i);
        bench.statusLabels[i]->setText(statusText(frame, row));
        bench.progressBars[i]->setValue(static_cast<float>((frame + row * 3) % 101));
    }
}

// A tree holding one ItemList of `count` items, 400 x 600 units, scrolled to the middle of its range
auto makeItemList(std::int32_t count) -> std::unique_ptr<ui::ControlTree>
{
    auto tree = std::make_unique<ui::ControlTree>();
    auto& list = tree->root().emplaceChild<ui::ItemList>();
    list.setOffsets({ 16.0f, 16.0f, 416.0f, 616.0f });
    std::vector<std::string> items;
    items.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count; ++i)
        items.push_back(std::format("assets/models/environment/props/item_{:06}.gltf", i));
    list.setItems(std::move(items));
    list.setSelected(count / 2);
    tree->layout(viewSize);
    list.setScrollOffset(list.maxScrollOffset() * 0.5f);
    return tree;
}

auto elapsedUs(Clock::time_point start) -> double
{
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}

auto median(std::vector<double> values) -> double
{
    std::ranges::sort(values);
    return values.empty() ? 0.0 : values[values.size() / 2];
}

// The medians of laying out and drawing a tree each frame, in microseconds, and the draw commands of the last frame
struct ListTimes
{
    double layout{ 0.0 };
    double draw{ 0.0 };
    std::size_t commands{ 0 };
};

auto timeTree(ui::ControlTree& tree, const Options& options) -> ListTimes
{
    ui::DrawList list;
    std::vector<double> layoutUs;
    std::vector<double> drawUs;
    for (int frame = 0; frame < options.warmup + options.frames; ++frame)
    {
        const auto layoutStart = Clock::now();
        tree.layout(viewSize);
        const double layout = elapsedUs(layoutStart);

        const auto drawStart = Clock::now();
        list.clear();
        tree.draw(list);
        const double draw = elapsedUs(drawStart);

        if (frame < options.warmup)
            continue;
        layoutUs.push_back(layout);
        drawUs.push_back(draw);
    }
    return { .layout = median(layoutUs), .draw = median(drawUs), .commands = list.commands().size() };
}

auto parse(int argc, char** argv, Options& options) -> bool
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view arg{ argv[i] };
        const auto value = [&](int& out) {
            if (i + 1 >= argc)
                return false;
            const std::string_view text{ argv[++i] };
            return std::from_chars(text.data(), text.data() + text.size(), out).ec == std::errc{} && out > 0;
        };
        if ((arg == "--frames" && value(options.frames)) || (arg == "--warmup" && value(options.warmup)))
            continue;
        std::println(stderr, "usage: aegis-bench-ui [--frames <n>] [--warmup <n>]");
        return false;
    }
    return true;
}
}

auto main(int argc, char** argv) -> int
{
    Options options;
    if (!parse(argc, argv, options))
        return 1;

    auto inter = readInter();
    if (!inter)
    {
        std::println(stderr, "aegis-bench-ui: cannot read {}", (aegis::paths::content() / "fonts/Inter-Regular.ttf").string());
        return 1;
    }
    const ui::Font& font = *inter;
    ui::ControlTree::setDefaultFont(aegis::assets::AssetRef<ui::Font>::ready(aegis::assets::engine::defaultFont, std::move(inter)));

    auto bench = makeBench();
    ui::DrawList list;
    const std::array<const ui::DrawList*, 1> drawLists{ &list };
    ui::detail::CanvasQuads quads;
    const std::unordered_map<const aegis::assets::Texture*, ui::CanvasTexture> textures;
    // Every glyph packs against the one font's atlas as it is now; no image is made
    const ui::detail::AtlasLookup atlases = [&font](const ui::Font& asked) -> std::optional<ui::AtlasImage> {
        if (&asked != &font)
            return std::nullopt;
        return ui::AtlasImage{ .width = font.atlas().width(), .height = font.atlas().height() };
    };

    std::vector<double> layoutUs;
    std::vector<double> drawUs;
    std::vector<double> packUs;
    std::vector<double> frameUs;
    for (int frame = 0; frame < options.warmup + options.frames; ++frame)
    {
        advance(*bench, frame);

        const auto layoutStart = Clock::now();
        bench->tree.layout(viewSize);
        const double layout = elapsedUs(layoutStart);

        const auto drawStart = Clock::now();
        list.clear();
        bench->tree.draw(list);
        const double draw = elapsedUs(drawStart);

        const auto packStart = Clock::now();
        ui::detail::packCanvasQuads(drawLists, textures, atlases, quads);
        const double pack = elapsedUs(packStart);

        if (frame < options.warmup)
            continue;
        layoutUs.push_back(layout);
        drawUs.push_back(draw);
        packUs.push_back(pack);
        frameUs.push_back(layout + draw + pack);
    }

    std::size_t vertices = 0;
    for (const ui::detail::CanvasDraw& draw : quads.draws)
        vertices += std::size_t{ draw.quadCount } * draw.verticesPerQuad;

    // Theme lookups alone: four per control, of the kinds a draw makes, timed over several passes
    constexpr int lookupPasses = 200;
    std::size_t found = 0;
    const auto lookupStart = Clock::now();
    for (int pass = 0; pass < lookupPasses; ++pass)
    {
        for (const ui::Control* control : bench->controls)
        {
            found += control->themeStyleBox("normal") != nullptr ? 1 : 0;
            found += control->themeColor("fontColor").has_value() ? 1 : 0;
            found += control->themeConstant("outlineSize").has_value() ? 1 : 0;
            found += control->themeFontSize() > 0.0f ? 1 : 0;
        }
    }
    const double lookupUs = elapsedUs(lookupStart);
    const double lookups = static_cast<double>(lookupPasses) * static_cast<double>(bench->controls.size()) * 4.0;

    std::println("aegis-bench-ui: {} controls, {} frames after {} to warm up, median per frame", bench->controls.size(), options.frames, options.warmup);
    std::println("  layout          {:9.1f} us", median(layoutUs));
    std::println("  draw            {:9.1f} us", median(drawUs));
    std::println("  pack quads      {:9.1f} us", median(packUs));
    std::println("  frame           {:9.1f} us", median(frameUs));
    std::println("  draw commands   {:9}", list.commands().size());
    std::println("  quads           {:9}", quads.quads.size());
    std::println("  vertices        {:9}", vertices);
    std::println("  theme lookup    {:9.1f} ns ({} controls x 4: {:.1f} us; {} found)", lookupUs * 1000.0 / lookups, bench->controls.size(),
        lookupUs / lookupPasses, found / lookupPasses);

    // Item lists, each on its own tree and scrolled to its middle: layout and draw, median per frame
    std::println("  item list, scrolled to the middle (layout + draw)");
    for (const std::int32_t count : { 100, 100'000 })
    {
        auto tree = makeItemList(count);
        const ListTimes times = timeTree(*tree, options);
        std::println("    {:>7} items {:9.1f} us (layout {:.1f}, draw {:.1f}; {} draw commands)", count, times.layout + times.draw, times.layout,
            times.draw, times.commands);
    }
    return 0;
}
