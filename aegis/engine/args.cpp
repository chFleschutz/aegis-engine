module aegis.engine;

import std;

namespace aegis
{
namespace
{
constexpr std::uint32_t DEFAULT_HEADLESS_FRAMES{ 600 };

// parseArgs's options that every game takes, for helpText; the launcher adds --project and --dump-asset for a game
// that has a project folder
constexpr std::array ENGINE_OPTIONS{
    OptionHelp{ "--help", "Print this help and exit." },
    OptionHelp{ "--headless", "Render offscreen, with no window, input or UI. The run stops by itself,\nafter 600 frames unless --frames says otherwise." },
    OptionHelp{ "--frames <n>", "Render <n> frames, then exit." },
    OptionHelp{ "--screenshot <png>", "Save the last frame as PNG. Needs --headless." },
    OptionHelp{ "--frame-limit <fps>", "Render at most <fps> frames per second, 0 for no limit. Without it, the\nlimit in the player's settings, or none where they don't apply (the\neditor). A headless run ignores it." },
    OptionHelp{ "--frame-times <csv>", "Write one row per frame to <csv>: the frame's interval and each phase's\ntime, in microseconds (tools/frame-times.py reads it)." },
    OptionHelp{ "--width <n>", "The window's width, or the offscreen target's when headless (1920)." },
    OptionHelp{ "--height <n>", "The window's height, or the offscreen target's when headless (1080)." },
    OptionHelp{ "--present-mode <mode>", "How the window shows the frames: mailbox (the newest at each refresh),\nfifo (vsync) or immediate (at once, may tear). A display without the\nmode gets fifo. Without it, vsync as the player's settings say, or\nmailbox where they don't apply (the editor)." },
    OptionHelp{ "--scene <path>", "The scene file to start with, by its path in the project's content/\nfolder. Defaults to the game's own." },
};

// A whole number, which may be 0 only for an option where that means something
auto parseCount(std::string_view option, std::string_view value, bool allowZero = false) -> std::expected<std::uint32_t, EngineError>
{
    std::uint32_t count{ 0 };
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
    if (error != std::errc{} || end != value.data() + value.size() || (count == 0 && !allowZero))
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("{} needs a positive integer{}, got '{}'", option, allowZero ? " or 0" : "", value)) };
    return count;
}

auto parsePresentMode(std::string_view value) -> std::expected<rhi::PresentMode, EngineError>
{
    if (value == "mailbox")
        return rhi::PresentMode::Mailbox;
    if (value == "fifo")
        return rhi::PresentMode::Fifo;
    if (value == "immediate")
        return rhi::PresentMode::Immediate;
    return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("--present-mode needs mailbox, fifo or immediate, got '{}'", value)) };
}
}

auto parseArgs(std::span<const char* const> args) -> std::expected<AppDesc, EngineError>
{
    AppDesc desc;
    for (std::size_t i = 1; i < args.size(); ++i)
    {
        const std::string_view arg{ args[i] };
        const auto hasValue = i + 1 < args.size();
        const auto takesValue = arg == "--screenshot" || arg == "--frame-times" || arg == "--project" || arg == "--scene" ||
                                arg == "--dump-asset" || arg == "--frames" || arg == "--width" || arg == "--height" ||
                                arg == "--present-mode" || arg == "--frame-limit";
        if (takesValue && !hasValue)
            return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("{} needs a value", arg)) };

        if (arg == "--help")
        {
            desc.help = true;
        }
        else if (arg == "--headless")
        {
            desc.headless = true;
        }
        else if (arg == "--screenshot")
        {
            desc.screenshot = args[++i];
        }
        else if (arg == "--frame-times")
        {
            desc.frameTimes = args[++i]; // argv is in the native narrow encoding, as path expects
        }
        else if (arg == "--project")
        {
            desc.project = args[++i]; // argv is in the native narrow encoding, as path expects
        }
        else if (arg == "--scene")
        {
            desc.scene = args[++i];
        }
        else if (arg == "--dump-asset")
        {
            desc.dumpAsset = args[++i];
        }
        else if (arg == "--frame-limit")
        {
            const auto limit = parseCount(arg, args[++i], true);
            if (!limit)
                return std::unexpected{ limit.error() };
            desc.frameLimit = *limit;
        }
        else if (arg == "--present-mode")
        {
            const auto mode = parsePresentMode(args[++i]);
            if (!mode)
                return std::unexpected{ mode.error() };
            desc.presentMode = *mode;
        }
        else if (arg == "--frames" || arg == "--width" || arg == "--height")
        {
            const auto count = parseCount(arg, args[++i]);
            if (!count)
                return std::unexpected{ count.error() };
            auto& target = arg == "--frames" ? desc.frames : arg == "--width" ? desc.width
                                                                              : desc.height;
            target = *count;
        }
        else if (arg.starts_with("--") && arg.size() > 2)
        {
            // The shell's: it validates them in onStartup
            auto& option = desc.shellOptions.emplace_back(ShellOption{ .name = std::string{ arg } });
            if (hasValue && !std::string_view{ args[i + 1] }.starts_with("--"))
                option.value = args[++i];
        }
        else
        {
            return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("Unknown argument '{}'", arg)) };
        }
    }

    if (!desc.screenshot.empty() && !desc.headless)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "--screenshot needs --headless") };
    // Headless has no window to close, so it always stops by itself.
    if (desc.headless && desc.frames == 0)
        desc.frames = DEFAULT_HEADLESS_FRAMES;
    // A headless run (a test, a screenshot) renders the startup scene whole from its first frame, so its frames repeat
    desc.waitForStartupAssets = desc.headless;
    return desc;
}

auto parseArgs(int argc, char** argv) -> std::expected<AppDesc, EngineError>
{
    const std::vector<const char*> args(argv, argv + argc);
    return parseArgs(std::span<const char* const>{ args });
}

auto helpText(std::string_view program, std::string_view overview, std::span<const OptionHelp> shellOptions) -> std::string
{
    std::vector<OptionHelp> options{ std::from_range, ENGINE_OPTIONS };
    options.append_range(shellOptions);
    std::ranges::sort(options, {}, &OptionHelp::name);
    return formatHelp(overview, std::format("{} [options]", program), options);
}

auto formatHelp(std::string_view overview, std::string_view usage, std::span<const OptionHelp> options) -> std::string
{
    const auto width = std::ranges::max(options | std::views::transform([](const OptionHelp& option) { return option.name.size(); }));

    auto text = std::format("OVERVIEW: {}\n\nUSAGE: {}\n\nOPTIONS:\n", overview, usage);
    for (const auto& option : options)
    {
        // "  --name   - first line", the description's further lines under its first
        auto lines = option.description | std::views::split('\n');
        auto line = lines.begin();
        std::format_to(std::back_inserter(text), "  {:<{}} - {}\n", option.name, width, std::string_view{ *line });
        for (++line; line != lines.end(); ++line)
            std::format_to(std::back_inserter(text), "  {:<{}}   {}\n", "", width, std::string_view{ *line });
    }
    return text;
}

auto tryHelp(std::string_view program) -> std::string
{
    return std::format("Try '{} --help'.", program);
}

auto rejectShellOptions(std::span<const ShellOption> options) -> std::expected<void, EngineError>
{
    if (options.empty())
        return {};
    return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::format("Unknown option '{}'", options.front().name)) };
}
}
