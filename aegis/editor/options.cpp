module aegis.editor;
import std;
import aegis.assets.data;
import aegis.engine;

namespace aegis::editor
{
namespace
{
auto invalid(std::string message) -> std::unexpected<EngineError>
{
    return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = std::move(message) } };
}
}

auto parseOptions(std::span<const ShellOption> options) -> std::expected<EditorOptions, EngineError>
{
    EditorOptions parsed;
    for (const auto& option : options)
    {
        const auto& name = option.name;
        if (name == "--editor-panels" || name == "--editor-select" || name == "--editor-stop" || name == "--editor-edit-ui" ||
            name == "--editor-edit-skeleton" || name == "--editor-edit-asset" || name == "--editor-inspect")
        {
            if (!option.value)
                return invalid(std::format("{} needs a value", name));
            if (name == "--editor-select")
                parsed.select = *option.value;
            else if (name == "--editor-edit-ui")
                parsed.editUi = *option.value;
            else if (name == "--editor-edit-skeleton")
            {
                const auto id = assets::AssetId::parse(*option.value);
                if (!id)
                    return invalid(std::format("--editor-edit-skeleton takes a skeleton's asset ID (16 hex digits), got '{}'", *option.value));
                parsed.editSkeleton = id->value;
            }
            else if (name == "--editor-edit-asset")
            {
                if (option.value->empty())
                    return invalid("--editor-edit-asset takes an asset path, such as materials/brushed_metal.material, or an asset ID (16 hex digits)");
                parsed.editAsset = *option.value;
                const auto id = assets::AssetId::parse(*option.value);
                parsed.editAssetId = id ? std::optional{ id->value } : std::nullopt;
            }
            else if (name == "--editor-inspect")
            {
                if (option.value->empty())
                    return invalid("--editor-inspect takes the full name of a frame-graph texture, such as Main/Normal");
                parsed.inspect = *option.value;
            }
            else if (name == "--editor-stop")
            {
                const auto& text = *option.value;
                int frames{ 0 };
                const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), frames);
                if (error != std::errc{} || end != text.data() + text.size() || frames < 1)
                    return invalid(std::format("--editor-stop takes a number of frames of at least 1, got '{}'", text));
                parsed.stopAfter = frames;
            }
            else
            {
                // The last --editor-panels counts
                parsed.allPanels = *option.value == "all";
                parsed.panels.clear();
                if (parsed.allPanels)
                    continue;
                const auto empty = [&] { return invalid(std::format("--editor-panels takes 'all' or panel names separated by commas, got '{}'", *option.value)); };
                if (option.value->empty()) // split gives no part at all
                    return empty();
                for (const auto part : std::views::split(std::string_view{ *option.value }, ','))
                {
                    const std::string_view panel{ part.begin(), part.end() };
                    if (panel.empty())
                        return empty();
                    parsed.panels.emplace_back(panel);
                }
            }
        }
        else if (name == "--editor-play" || name == "--editor-full-viewport" || name == "--editor-fold" || name == "--editor-check-stats" ||
                 name == "--editor-check-graph" || name == "--editor-no-timings")
        {
            if (option.value)
                return invalid(std::format("{} takes no value, got '{}'", name, *option.value));
            auto& flag = name == "--editor-play"            ? parsed.play
                         : name == "--editor-full-viewport" ? parsed.fullViewport
                         : name == "--editor-fold"          ? parsed.fold
                         : name == "--editor-check-stats"   ? parsed.checkStats
                         : name == "--editor-check-graph"   ? parsed.checkGraph
                                                            : parsed.noTimings;
            flag = true;
        }
        else
        {
            return invalid(std::format("Unknown option '{}'", name));
        }
    }
    return parsed;
}
}
