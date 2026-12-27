module aegis.project_file;

import std;
import aegis.physics;
import aegis.platform;
import aegis.reflect;
import aegis.serialize;

namespace aegis
{
namespace
{
using reflect::Node;
using serialize::ErrorCode;
using serialize::makeError;

template<typename T>
using Result = std::expected<T, serialize::Error>;

// Fails for a member of 'object' that is not in 'known'.
auto checkKeys(const Node& object, std::string_view where, std::initializer_list<std::string_view> known) -> Result<void>
{
    for (const auto& member : object.items)
    {
        if (std::ranges::find(known, member.key) == known.end())
            return makeError(ErrorCode::InvalidData, std::format("{}: unknown key '{}'", where, member.key), member.line);
    }
    return {};
}

auto expectKind(const Node& node, Node::Kind kind, std::string_view what) -> Result<void>
{
    if (node.kind != kind)
        return makeError(ErrorCode::InvalidData, std::format("{} must be {}, not {}", what, reflect::nodeKindName(kind), reflect::nodeKindName(node.kind)), node.line);
    return {};
}

auto readSource(const Node& node, std::string_view what) -> Result<platform::InputSource>
{
    if (auto kind = expectKind(node, Node::Kind::String, what); !kind)
        return std::unexpected{ std::move(kind.error()) };
    const auto source = platform::parseInputSource(node.text);
    if (!source)
        return makeError(ErrorCode::InvalidData, std::format("{}: unknown input '{}'", what, node.text), node.line);
    return *source;
}

auto readAxisBinding(const Node& node, std::string_view axis) -> Result<platform::AxisBinding>
{
    const auto what = std::format("a binding of the axis '{}'", axis);
    if (auto kind = expectKind(node, Node::Kind::Object, what); !kind)
        return std::unexpected{ std::move(kind.error()) };
    if (auto keys = checkKeys(node, what, { "negative", "positive", "axis", "scale" }); !keys)
        return std::unexpected{ std::move(keys.error()) };

    float scale = 1.0f;
    if (const auto* scaleNode = node.find("scale"))
    {
        // Checked as the float it becomes: a double can be too large or too small for one
        scale = static_cast<float>(scaleNode->number().value_or(0.0));
        if (!std::isfinite(scale) || scale == 0.0f)
            return makeError(ErrorCode::InvalidData, std::format("{}: 'scale' must be a finite number other than 0", what), scaleNode->line);
    }

    const auto* negative = node.find("negative");
    const auto* positive = node.find("positive");
    if (const auto* gamepadAxis = node.find("axis"))
    {
        if (negative || positive)
            return makeError(ErrorCode::InvalidData, std::format("{} has 'axis' or 'negative' and 'positive', not both", what), node.line);
        auto source = readSource(*gamepadAxis, what);
        if (!source)
            return std::unexpected{ std::move(source.error()) };
        if (!std::holds_alternative<platform::GamepadAxis>(*source))
            return makeError(ErrorCode::InvalidData, std::format("{}: '{}' is no gamepad axis", what, gamepadAxis->text), gamepadAxis->line);
        return platform::AxisBinding{ .source = std::get<platform::GamepadAxis>(*source), .scale = scale };
    }
    if (!negative || !positive)
        return makeError(ErrorCode::InvalidData, std::format("{} needs 'axis', or 'negative' and 'positive'", what), node.line);
    auto negativeSource = readSource(*negative, what);
    if (!negativeSource)
        return std::unexpected{ std::move(negativeSource.error()) };
    auto positiveSource = readSource(*positive, what);
    if (!positiveSource)
        return std::unexpected{ std::move(positiveSource.error()) };
    // A stick pushed the other way never counts as down, so a gamepad axis in a pair could stay silent
    for (const auto& [side, source] : { std::pair{ negative, *negativeSource }, std::pair{ positive, *positiveSource } })
    {
        if (std::holds_alternative<platform::GamepadAxis>(source))
            return makeError(ErrorCode::InvalidData, std::format("{}: the gamepad axis '{}' goes in 'axis', not in a pair", what, side->text), side->line);
    }
    return platform::AxisBinding{ .source = platform::AxisPair{ *negativeSource, *positiveSource }, .scale = scale };
}

// The keys of an axis binding whose value names an input
constexpr std::array<std::string_view, 3> axisInputKeys{ "negative", "positive", "axis" };

// The first input that 'node', an action's or axis's value, names and this build doesn't know; null for none. It looks
// only where an input's name belongs, so a string elsewhere stays the wrong shape: at the items of an action's array, or
// with 'keys' at these members of an axis's.
auto findUnknownInput(const Node& node, std::span<const std::string_view> keys) -> const Node*
{
    const auto isUnknown = [](const Node* input) { return input && input->kind == Node::Kind::String && !platform::parseInputSource(input->text); };
    if (node.kind != Node::Kind::Array)
        return nullptr;
    for (const auto& item : node.items)
    {
        if (keys.empty() && isUnknown(&item))
            return &item;
        for (const auto key : keys)
        {
            if (const auto* input = item.find(key); isUnknown(input))
                return input;
        }
    }
    return nullptr;
}

// Whether 'node', an action or axis, names an input this build doesn't know, and so goes to 'skipped' if there is one
auto skipUnknown(const Node& node, std::span<const std::string_view> keys, std::vector<SkippedBindings>* skipped) -> bool
{
    const auto* unknown = skipped ? findUnknownInput(node, keys) : nullptr;
    if (!unknown)
        return false;
    skipped->push_back({ .name = node.key, .reason = std::format("unknown input '{}'", unknown->text), .line = unknown->line });
    return true;
}

// The error of writeInputBindings for a binding that readInput would refuse
auto unwritable(std::string_view what, std::string_view why) -> std::unexpected<serialize::Error>
{
    return makeError(ErrorCode::InvalidValue, std::format("{}: {}", what, why));
}

auto writeSource(const platform::InputSource& source, std::string_view what) -> Result<Node>
{
    const auto name = platform::inputSourceName(source);
    if (name.empty())
        return unwritable(what, "an input without a name");
    return Node::makeString(std::string{ name });
}

auto writeAxisBinding(const platform::AxisBinding& binding, std::string_view what) -> Result<Node>
{
    if (!std::isfinite(binding.scale) || binding.scale == 0.0f)
        return unwritable(what, std::format("the scale {}, which must be a finite number other than 0", binding.scale));

    auto node = Node::makeObject();
    if (const auto* gamepadAxis = std::get_if<platform::GamepadAxis>(&binding.source))
    {
        auto source = writeSource(*gamepadAxis, what);
        if (!source)
            return source;
        node.add("axis", std::move(*source));
    }
    else
    {
        const auto& pair = std::get<platform::AxisPair>(binding.source);
        for (const auto& [side, input] : { std::pair{ "negative", pair.negative }, std::pair{ "positive", pair.positive } })
        {
            if (std::holds_alternative<platform::GamepadAxis>(input))
                return unwritable(what, "a gamepad axis in a pair");
            auto source = writeSource(input, what);
            if (!source)
                return source;
            node.add(side, std::move(*source));
        }
    }
    if (binding.scale != 1.0f)
        node.add("scale", Node::makeNumber(std::format("{}", binding.scale))); // The shortest text that reads back the same
    return node;
}

auto readString(const Node& node, std::string_view what) -> Result<std::string>
{
    if (auto kind = expectKind(node, Node::Kind::String, what); !kind)
        return std::unexpected{ std::move(kind.error()) };
    return node.text;
}
}

auto readInput(const Node& input, std::vector<SkippedBindings>* skipped) -> std::expected<platform::InputMap, serialize::Error>
{
    if (auto kind = expectKind(input, Node::Kind::Object, "'input'"); !kind)
        return std::unexpected{ std::move(kind.error()) };
    if (auto keys = checkKeys(input, "'input'", { "actions", "axes", "deadZone" }); !keys)
        return std::unexpected{ std::move(keys.error()) };

    platform::InputMap map;
    if (const auto* actions = input.find("actions"))
    {
        if (auto kind = expectKind(*actions, Node::Kind::Object, "'actions'"); !kind)
            return std::unexpected{ std::move(kind.error()) };
        for (const auto& action : actions->items)
        {
            if (skipUnknown(action, {}, skipped))
                continue;
            const auto what = std::format("the action '{}'", action.key);
            if (auto kind = expectKind(action, Node::Kind::Array, what); !kind)
                return std::unexpected{ std::move(kind.error()) };
            std::vector<platform::InputSource> sources;
            for (const auto& item : action.items)
            {
                auto source = readSource(item, what);
                if (!source)
                    return std::unexpected{ std::move(source.error()) };
                sources.push_back(*source);
            }
            if (!map.addAction(action.key, std::move(sources)))
                return makeError(ErrorCode::InvalidData, std::format("the name '{}' is taken twice", action.key), action.line);
        }
    }
    if (const auto* axes = input.find("axes"))
    {
        if (auto kind = expectKind(*axes, Node::Kind::Object, "'axes'"); !kind)
            return std::unexpected{ std::move(kind.error()) };
        for (const auto& axis : axes->items)
        {
            if (skipUnknown(axis, axisInputKeys, skipped))
                continue;
            if (auto kind = expectKind(axis, Node::Kind::Array, std::format("the axis '{}'", axis.key)); !kind)
                return std::unexpected{ std::move(kind.error()) };
            std::vector<platform::AxisBinding> bindings;
            for (const auto& item : axis.items)
            {
                auto binding = readAxisBinding(item, axis.key);
                if (!binding)
                    return std::unexpected{ std::move(binding.error()) };
                bindings.push_back(*binding);
            }
            if (!map.addAxis(axis.key, std::move(bindings)))
                return makeError(ErrorCode::InvalidData, std::format("the name '{}' is taken twice", axis.key), axis.line);
        }
    }
    if (const auto* deadZone = input.find("deadZone"))
    {
        const auto value = deadZone->number();
        if (!value || *value < 0.0 || *value >= 1.0)
            return makeError(ErrorCode::InvalidData, "'deadZone' must be a number from 0 up to 1", deadZone->line);
        map.setDeadZone(static_cast<float>(*value));
    }
    return map;
}

auto writeInputBindings(const platform::InputMap& bindings) -> std::expected<std::string, serialize::Error>
{
    auto input = Node::makeObject();
    if (const auto names = bindings.actionNames(); !names.empty())
    {
        auto& actions = input.add("actions", Node::makeObject());
        for (const auto& name : names)
        {
            auto& action = actions.add(name, Node::makeArray());
            for (const auto& source : *bindings.action(name))
            {
                auto node = writeSource(source, std::format("the action '{}'", name));
                if (!node)
                    return std::unexpected{ std::move(node.error()) };
                action.push(std::move(*node));
            }
        }
    }
    if (const auto names = bindings.axisNames(); !names.empty())
    {
        auto& axes = input.add("axes", Node::makeObject());
        for (const auto& name : names)
        {
            auto& axis = axes.add(name, Node::makeArray());
            for (const auto& binding : *bindings.axis(name))
            {
                auto node = writeAxisBinding(binding, std::format("a binding of the axis '{}'", name));
                if (!node)
                    return std::unexpected{ std::move(node.error()) };
                axis.push(std::move(*node));
            }
        }
    }
    const float deadZone = bindings.deadZone();
    if (!(deadZone >= 0.0f && deadZone < 1.0f))
        return unwritable("the dead zone", std::format("{} is not from 0 up to 1", deadZone));
    if (deadZone != platform::InputMap::DEFAULT_DEAD_ZONE)
        input.add("deadZone", Node::makeNumber(std::format("{}", deadZone)));
    return serialize::writeJson(input);
}

auto layInputBindings(platform::InputMap& map, const platform::InputMap& bindings) -> std::vector<SkippedBindings>
{
    std::vector<SkippedBindings> skipped;
    for (const auto& name : bindings.actionNames())
    {
        if (!map.setAction(name, *bindings.action(name)))
            skipped.push_back({ .name = name, .reason = "the project has no action of this name" });
    }
    for (const auto& name : bindings.axisNames())
    {
        if (!map.setAxis(name, *bindings.axis(name)))
            skipped.push_back({ .name = name, .reason = "the project has no axis of this name" });
    }
    return skipped;
}

auto changedInputBindings(const platform::InputMap& map, const platform::InputMap& project) -> platform::InputMap
{
    platform::InputMap changed;
    for (const auto& name : map.actionNames())
    {
        const auto* own = project.action(name);
        if (const auto& sources = *map.action(name); !own || *own != sources)
            changed.addAction(name, sources);
    }
    for (const auto& name : map.axisNames())
    {
        const auto* own = project.axis(name);
        if (const auto& bindings = *map.axis(name); !own || *own != bindings)
            changed.addAxis(name, bindings);
    }
    return changed;
}

namespace
{
auto readLayerName(const Node& node, std::string_view what) -> Result<std::string_view>
{
    if (auto kind = expectKind(node, Node::Kind::String, what); !kind)
        return std::unexpected{ std::move(kind.error()) };
    return std::string_view{ node.text };
}

auto readPhysics(const Node& physicsNode) -> Result<physics::CollisionLayers>
{
    if (auto kind = expectKind(physicsNode, Node::Kind::Object, "'physics'"); !kind)
        return std::unexpected{ std::move(kind.error()) };
    if (auto keys = checkKeys(physicsNode, "'physics'", { "layers", "ignore" }); !keys)
        return std::unexpected{ std::move(keys.error()) };

    physics::CollisionLayers layers;
    if (const auto* names = physicsNode.find("layers"))
    {
        if (auto kind = expectKind(*names, Node::Kind::Array, "'layers'"); !kind)
            return std::unexpected{ std::move(kind.error()) };
        for (const auto& item : names->items)
        {
            auto name = readLayerName(item, "a layer");
            if (!name)
                return std::unexpected{ std::move(name.error()) };
            if (name->empty())
                return makeError(ErrorCode::InvalidData, "a layer needs a name", item.line);
            if (layers.index(*name))
                return makeError(ErrorCode::InvalidData, std::format("the layer '{}' is named twice", *name), item.line);
            if (layers.count() == physics::CollisionLayers::MAX_LAYERS)
                return makeError(ErrorCode::InvalidData, std::format("'layers': '{}' is one too many, {} layers at most with Default", *name, physics::CollisionLayers::MAX_LAYERS), item.line);
            layers.add(*name);
        }
    }
    if (const auto* ignore = physicsNode.find("ignore"))
    {
        if (auto kind = expectKind(*ignore, Node::Kind::Array, "'ignore'"); !kind)
            return std::unexpected{ std::move(kind.error()) };
        for (const auto& pair : ignore->items)
        {
            if (auto kind = expectKind(pair, Node::Kind::Array, "a pair in 'ignore'"); !kind)
                return std::unexpected{ std::move(kind.error()) };
            if (pair.items.size() != 2)
                return makeError(ErrorCode::InvalidData, std::format("a pair in 'ignore' names two layers, not {}", pair.items.size()), pair.line);
            std::array<std::string_view, 2> names;
            for (std::size_t i = 0; i < names.size(); ++i)
            {
                const auto& item = pair.items[i];
                auto name = readLayerName(item, "a layer in 'ignore'");
                if (!name)
                    return std::unexpected{ std::move(name.error()) };
                if (name->empty() || !layers.index(*name))
                    return makeError(ErrorCode::InvalidData, std::format("'ignore': unknown layer '{}'", *name), item.line);
                names[i] = *name;
            }
            layers.ignore(names[0], names[1]);
        }
    }
    return layers;
}

// A path in the project's content (contentPath).
auto readContentPath(const Node& node, std::string_view what) -> Result<std::string>
{
    const auto text = readString(node, what);
    if (!text)
        return std::unexpected{ text.error() };
    if (text->empty())
        return makeError(ErrorCode::InvalidData, std::format("{} needs a path in the content", what), node.line);
    auto path = contentPath(*text);
    if (!path)
        return makeError(ErrorCode::InvalidData, std::format("{}: '{}' is no path inside the project's content", what, *text), node.line);
    return std::move(*path);
}

struct CookPaths
{
    std::vector<std::string> include;
    std::vector<std::string> exclude;
};

// 'path' without its last '/', which only marks a folder.
auto withoutSlash(std::string_view path) -> std::string_view
{
    return path.ends_with('/') ? path.substr(0, path.size() - 1) : path;
}

// The section 'cook' of a project whose icon is 'icon' (empty for none), which the cook takes as if 'include' named it.
auto readCook(const Node& cook, std::string_view icon) -> Result<CookPaths>
{
    if (auto kind = expectKind(cook, Node::Kind::Object, "'cook'"); !kind)
        return std::unexpected{ std::move(kind.error()) };
    if (auto keys = checkKeys(cook, "'cook'", { "include", "exclude" }); !keys)
        return std::unexpected{ std::move(keys.error()) };

    CookPaths read;
    for (auto [key, list] : { std::pair{ "include", &read.include }, std::pair{ "exclude", &read.exclude } })
    {
        const auto* paths = cook.find(key);
        if (!paths)
            continue;
        if (auto kind = expectKind(*paths, Node::Kind::Array, std::format("'{}'", key)); !kind)
            return std::unexpected{ std::move(kind.error()) };
        for (const auto& item : paths->items)
        {
            auto path = readContentPath(item, std::format("a path in '{}'", key));
            if (!path)
                return std::unexpected{ std::move(path.error()) };
            list->push_back(std::move(*path));
        }
    }
    for (std::size_t i = 0; i < read.exclude.size(); ++i)
    {
        const auto path = withoutSlash(read.exclude[i]);
        const auto line = cook.find("exclude")->items[i].line;
        if (std::ranges::contains(read.include, path, withoutSlash))
            return makeError(ErrorCode::InvalidData, std::format("'{}' is in both 'include' and 'exclude'", path), line);
        if (path == icon)
            return makeError(ErrorCode::InvalidData, std::format("'exclude' names the icon '{}', which the cook takes", path), line);
    }
    return read;
}
}

auto contentPath(std::string_view path) -> std::optional<std::string>
{
    std::string text{ path };
    std::ranges::replace(text, '\\', '/');
    // A drive letter on any platform: the project must open on Windows too, where ':' names no file
    if (text.starts_with('/') || text.contains(':'))
        return std::nullopt;
    std::string normalised;
    for (const auto part : std::views::split(text, '/'))
    {
        const std::string_view name{ part.begin(), part.end() };
        if (name == "..")
            return std::nullopt;
        if (name.empty() || name == ".")
            continue;
        if (!normalised.empty())
            normalised += '/';
        normalised += name;
    }
    if (normalised.empty())
        return std::nullopt;
    if (text.ends_with('/'))
        normalised += '/';
    return normalised;
}

auto parseProjectFile(std::string_view text) -> std::expected<ProjectFile, serialize::Error>
{
    auto root = serialize::parseJson(text);
    if (!root)
        return std::unexpected{ std::move(root.error()) };
    if (auto kind = expectKind(*root, Node::Kind::Object, "the project file"); !kind)
        return std::unexpected{ std::move(kind.error()) };
    if (auto keys = checkKeys(*root, "the project file", { "name", "version", "icon", "input", "physics", "cook" }); !keys)
        return std::unexpected{ std::move(keys.error()) };

    ProjectFile file;
    for (auto [key, value] : { std::pair{ "name", &file.name }, std::pair{ "version", &file.version } })
    {
        const auto* node = root->find(key);
        if (!node)
            continue;
        auto text = readString(*node, std::format("'{}'", key));
        if (!text)
            return std::unexpected{ std::move(text.error()) };
        *value = std::move(*text);
    }
    if (const auto* icon = root->find("icon"))
    {
        auto path = readContentPath(*icon, "'icon'");
        if (!path)
            return std::unexpected{ std::move(path.error()) };
        file.icon = std::move(*path);
    }
    if (const auto* input = root->find("input"))
    {
        auto map = readInput(*input);
        if (!map)
            return std::unexpected{ std::move(map.error()) };
        file.input = std::move(*map);
    }
    if (const auto* physicsNode = root->find("physics"))
    {
        auto layers = readPhysics(*physicsNode);
        if (!layers)
            return std::unexpected{ std::move(layers.error()) };
        file.physics = std::move(*layers);
    }
    if (const auto* cook = root->find("cook"))
    {
        auto paths = readCook(*cook, file.icon);
        if (!paths)
            return std::unexpected{ std::move(paths.error()) };
        file.cookInclude = std::move(paths->include);
        file.cookExclude = std::move(paths->exclude);
    }
    return file;
}

auto cookIncludes(const ProjectFile& file) -> std::vector<std::string>
{
    auto include = file.cookInclude;
    if (!file.icon.empty() && std::ranges::find(include, file.icon) == include.end())
        include.push_back(file.icon);
    return include;
}

auto loadProjectFile(const std::filesystem::path& project) -> std::expected<ProjectFile, std::string>
{
    if (project.empty())
        return ProjectFile{};
    const auto path = project / PROJECT_FILE_NAME;
    std::error_code error;
    if (!std::filesystem::exists(path, error))
        return ProjectFile{};

    std::ifstream stream{ path, std::ios::binary };
    if (!stream)
        return std::unexpected{ std::format("'{}': cannot open it", path.string()) };
    const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
    auto file = parseProjectFile(text);
    if (!file)
        return std::unexpected{ std::format("'{}': {}", path.string(), serialize::describe(file.error())) };
    return std::move(*file);
}
}
