import std;
import aegis.test;

namespace aegis::test
{
namespace
{
// An option: its values as the usage text shows them (none: a switch), and the field they go to (none: a run's name alone).
struct Option
{
    using Field = std::variant<std::monostate, bool Options::*, std::uint32_t Options::*, std::optional<int> Options::*,
        std::pair<float, float> Options::*, std::string Options::*>;

    std::string_view name;
    std::string_view values{};
    Field field{};

    [[nodiscard]] auto valueCount() const -> std::size_t { return static_cast<std::size_t>(std::ranges::count(values, '<')); }
};

const std::vector<Option> knownOptions{
    { "--scene" },
    { "--check", "<name>", &Options::check },
    { "--gameplay" },
    { "--movement" },
    { "--shots" },
    { "--targets" },
    { "--locomotion" },
    { "--ui" },
    { "--controls" },
    { "--flow" },
    { "--debug-lines" },
    { "--ground-grid" },
    { "--view-worlds" },
    { "--inspect", "<full name>", &Options::inspect },
    { "--canvas" },
    { "--memory" },
    { "--material-file" },
    { "--hot-reload" },
    { "--editor" },
    { "--image", "<png>", &Options::image },
    { "--list" },
    { "--list=ctest" },
    { "--headless", "", &Options::headless },
    { "--frames", "<n>", &Options::frames },
    { "--no-samples", "", &Options::noSamples },
    { "--scene-file", "<path>", &Options::sceneFile },
    { "--gpu-driven", "", &Options::gpuDriven },
    { "--no-overlay", "", &Options::noOverlay },
    { "--no-clustered-lights", "", &Options::noClusteredLights },
    { "--no-ambient-occlusion", "", &Options::noAmbientOcclusion },
    { "--no-temporal-aa", "", &Options::noTemporalAa },
    { "--view-mode", "<mode>", &Options::viewMode },
    { "--inspect-mip", "<n>", &Options::inspectMip },
    { "--inspect-layer", "<n>", &Options::inspectLayer },
    { "--inspect-range", "<min> <max>", &Options::inspectRange },
    { "--screenshot", "<png>", &Options::screenshot },
    { "--reference", "<png>", &Options::compare },
    { "--compare", "<png>", &Options::compare },
    { "--tolerance", "<0-255>", &Options::tolerance },
    { "--build-type", "<type>", &Options::buildType },
    { "--golden", "<folder>", &Options::golden },
};

// What aegis-test does, by the option that picks it, and the other options the run needs or takes (pickRun).
struct Run
{
    std::string_view option; // Empty: the harness, which runs when no option picks another
    std::vector<std::string_view> needs;
    std::vector<std::string_view> takes;
    int (*start)(const Options&);
};

const std::vector<Run> runs{
    { "", {}, { "--headless", "--frames", "--no-samples", "--screenshot", "--reference", "--compare", "--tolerance" }, runHarness },
    { "--scene", {}, { "--headless", "--scene-file", "--gpu-driven", "--frames", "--no-overlay", "--no-clustered-lights", "--no-ambient-occlusion", "--no-temporal-aa", "--view-mode", "--screenshot", "--reference", "--compare", "--tolerance" }, runScene },
    { "--check", {}, { "--headless", "--gpu-driven", "--frames", "--screenshot", "--reference", "--compare", "--tolerance" }, runScene },
    { "--gameplay", { "--headless" }, { "--screenshot", "--reference", "--compare", "--tolerance" }, runGameplay },
    { "--movement", { "--headless" }, { "--screenshot" }, runMovement },
    { "--shots", { "--headless" }, { "--gpu-driven", "--screenshot", "--reference", "--compare", "--tolerance" }, runShots },
    { "--targets", { "--headless" }, { "--gpu-driven", "--screenshot" }, runTargets },
    { "--locomotion", { "--headless" }, { "--screenshot" }, runLocomotion },
    { "--ui", { "--headless" }, { "--screenshot" }, runUi },
    { "--controls", { "--headless" }, { "--screenshot", "--reference", "--compare", "--tolerance" }, runControls },
    { "--flow", { "--headless" }, {}, runFlow },
    { "--debug-lines", { "--headless" }, { "--gpu-driven", "--screenshot" }, runDebugLines },
    { "--ground-grid", { "--headless" }, { "--screenshot" }, runGroundGrid },
    { "--view-worlds", { "--headless" }, { "--gpu-driven", "--screenshot" }, runViewWorlds },
    { "--inspect", { "--headless" }, { "--gpu-driven", "--inspect-mip", "--inspect-layer", "--inspect-range", "--screenshot" }, runInspect },
    { "--canvas", { "--headless" }, { "--frames", "--screenshot", "--reference", "--compare", "--tolerance" }, runCanvas },
    { "--memory", { "--headless" }, {}, runMemory },
    { "--material-file", { "--headless" }, { "--gpu-driven", "--frames", "--screenshot" }, runMaterialFile },
    { "--hot-reload", { "--headless" }, { "--gpu-driven", "--frames", "--screenshot" }, runHotReload },
    { "--editor", { "--headless" }, { "--screenshot" }, runEditor },
    { "--image", {}, { "--reference", "--compare", "--tolerance" }, compareImage },
    { "--list", {}, {}, listSceneChecks },
    { "--list=ctest", { "--build-type", "--golden" }, { "--no-samples" }, listSceneCheckTests },
};

auto allows(const Run& run, std::string_view option) -> bool
{
    return option == run.option || std::ranges::contains(run.needs, option) || std::ranges::contains(run.takes, option);
}

// A run as a message names it
auto named(const Run& run) -> std::string_view
{
    return run.option.empty() ? "the triangle (no option)" : run.option;
}

// The options that pick a run, as a message lists them
auto runOptions() -> std::string
{
    std::string names;
    for (const auto& run : runs)
    {
        if (!run.option.empty())
            names += std::format("{}{}", names.empty() ? "" : ", ", run.option);
    }
    return names;
}

// The runs that allow 'option', as a message lists them
auto runsWith(std::string_view option) -> std::string
{
    std::string names;
    for (const auto& run : runs)
    {
        if (allows(run, option))
            names += std::format("{}{}", names.empty() ? "" : ", ", named(run));
    }
    return names;
}

// An option as the usage text shows it, with its values
auto shown(std::string_view name) -> std::string
{
    const auto option = std::ranges::find(knownOptions, name, &Option::name);
    return option->values.empty() ? std::string{ name } : std::format("{} {}", name, option->values);
}

auto usage() -> std::string
{
    std::string text{ "Usage:" };
    for (const auto& run : runs)
    {
        text += "\n  aegis-test";
        if (!run.option.empty())
            text += std::format(" {}", shown(run.option));
        for (const auto name : run.needs)
            text += std::format(" {}", shown(name));
        for (const auto name : run.takes)
            text += std::format(" [{}]", shown(name));
    }
    return text;
}

// 'text' as a number, with nothing after it
template<typename Number>
auto readNumber(std::string_view text, Number& into) -> bool
{
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), into);
    return error == std::errc{} && end == text.data() + text.size();
}

// An option's values, into its field: false when they aren't what it takes.
auto read(std::span<const std::string_view> /*values*/, bool& into) -> bool
{
    into = true;
    return true;
}

auto read(std::span<const std::string_view> values, std::uint32_t& into) -> bool
{
    return readNumber(values[0], into);
}

auto read(std::span<const std::string_view> values, std::optional<int>& into) -> bool
{
    return readNumber(values[0], into.emplace()) && *into >= 0 && *into <= 255;
}

auto read(std::span<const std::string_view> values, std::pair<float, float>& into) -> bool
{
    return readNumber(values[0], into.first) && readNumber(values[1], into.second);
}

auto read(std::span<const std::string_view> values, std::string& into) -> bool
{
    into = values[0];
    return !into.empty();
}

// Reads the values of the arguments into 'options'. Returns the names of the options given.
auto readArguments(std::span<const std::string_view> args, Options& options) -> std::expected<std::vector<std::string_view>, std::string>
{
    std::vector<std::string_view> given;
    while (!args.empty())
    {
        const auto name = args.front();
        const auto option = std::ranges::find(knownOptions, name, &Option::name);
        if (option == knownOptions.end())
            return std::unexpected{ std::format("Unknown argument '{}'", name) };
        const auto count = option->valueCount();
        if (args.size() <= count)
            return std::unexpected{ std::format("{} needs {}", name, option->values) };
        const auto values = args.subspan(1, count);
        const auto fits = std::visit(
            [&](auto field) {
                if constexpr (std::same_as<decltype(field), std::monostate>)
                    return true;
                else
                    return read(values, options.*field);
            },
            option->field);
        if (!fits)
            return std::unexpected{ std::format("{} takes {}, not {}", name, option->values, values) };
        given.push_back(name);
        args = args.subspan(1 + count);
    }
    return given;
}

// The one rule for what goes together: a command line picks at most one run, and gives only options that run needs or takes.
auto pickRun(std::span<const std::string_view> given) -> std::expected<const Run*, std::string>
{
    const Run* picked{ nullptr };
    for (const auto& run : runs)
    {
        if (!std::ranges::contains(given, run.option))
            continue;
        if (picked)
            return std::unexpected{ std::format("A run takes at most one of {}; got {} and {}", runOptions(), picked->option, run.option) };
        picked = &run;
    }
    if (!picked)
    {
        // These two alone ask for a scene
        const bool scene = std::ranges::contains(given, "--scene-file") || std::ranges::contains(given, "--gpu-driven");
        picked = &*std::ranges::find(runs, scene ? "--scene" : "", &Run::option);
    }

    for (const auto option : given)
    {
        if (!allows(*picked, option))
            return std::unexpected{ std::format("{} needs a run that takes it: {}, not {}", option, runsWith(option), named(*picked)) };
    }
    for (const auto option : picked->needs)
    {
        if (!std::ranges::contains(given, option))
            return std::unexpected{ std::format("{} needs {}", picked->option, shown(option)) };
    }
    return picked;
}

// --check: the options its run has, from what the check says of itself.
auto applyCheck(Options& options) -> std::expected<void, std::string>
{
    const auto* check = findSceneCheck(options.check);
    if (!check)
    {
        std::string names;
        for (const auto& known : sceneChecks())
            names += std::format("{}{}", names.empty() ? "" : ", ", known.info.name);
        return std::unexpected{ std::format("There is no scene check '{}'. The scene checks: {}", options.check, names) };
    }
    const auto& info = check->info;
    if (!info.runsOn(options.gpuDriven))
        return std::unexpected{ std::format("The scene check '{}' runs {} --gpu-driven only", info.name, options.gpuDriven ? "without" : "with") };
    // With fewer it could end before it checked anything, and pass
    const auto frames = info.framesOn(options.gpuDriven);
    if (options.frames != 0 && options.frames < frames)
        return std::unexpected{ std::format("The scene check '{}' needs at least {} frames", info.name, frames) };
    options.frames = std::max(options.frames, frames);
    options.sceneFile = info.scene;
    options.noOverlay = true;
    return {};
}

// The run the command line asks for, whose options go into 'options'
auto parse(std::span<const std::string_view> args, Options& options) -> std::expected<const Run*, std::string>
{
    const auto given = readArguments(args, options);
    if (!given)
        return std::unexpected{ given.error() };
    const auto run = pickRun(*given);
    if (!run)
        return run;

    const auto has = [&](std::string_view option) { return std::ranges::contains(*given, option); };
    if (has("--reference") && (has("--compare") || has("--tolerance")))
        return std::unexpected{ "--reference compares by a rule of its own, so it can't run with --compare or --tolerance" };
    if (has("--image") && options.compare.empty())
        return std::unexpected{ "--image compares a file with another, so it needs --reference <png> or --compare <png>" };
    if (!has("--image") && !options.compare.empty() && !options.headless)
        return std::unexpected{ "--reference and --compare need --headless" };
    if (!has("--reference") && !options.tolerance)
        options.tolerance = 0;
    if (has("--frames") && options.frames == 0)
        return std::unexpected{ "--frames needs a positive integer" };
    if (has("--check"))
    {
        if (auto applied = applyCheck(options); !applied)
            return std::unexpected{ applied.error() };
    }
    // Headless has no window to close, so it always stops by itself.
    if (options.headless && options.frames == 0)
        options.frames = 600;
    return run;
}
}
}

auto main(int argc, char** argv) -> int
{
    const std::vector<std::string_view> args(argv, argv + argc);
    aegis::test::Options options{ .program = std::string{ args[0] } };
    const auto run = aegis::test::parse(std::span{ args }.subspan(1), options);
    if (!run)
    {
        std::println("{}\n{}", run.error(), aegis::test::usage());
        return 2;
    }
    return (*run)->start(options);
}
