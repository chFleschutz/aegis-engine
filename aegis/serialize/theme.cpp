module aegis.serialize;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.ui;

namespace aegis::serialize
{
namespace
{
using reflect::FieldKind;
using reflect::Node;
using namespace detail;

constexpr std::string_view themeType{ "Theme" };

// The file's names of the states, in ControlState's order
constexpr auto stateNames = std::to_array<std::string_view>({ "normal", "hover", "pressed", "disabled", "focused" });
static_assert(stateNames.size() == ui::controlStateCount);

auto readFloat(const Node& node, std::string_view what) -> std::expected<float, Error>
{
    auto value = reflect::fromNode(FieldKind::Float, node);
    if (!value)
        return makeError(ErrorCode::InvalidValue, value.error(), std::format("{} must be a number", what), node.line);
    return std::get<float>(*value);
}

template<FieldKind Kind, class Vector>
auto readVector(const Node& node, std::string_view what, std::string_view shape) -> std::expected<Vector, Error>
{
    auto value = reflect::fromNode(Kind, node);
    if (!value)
        return makeError(ErrorCode::InvalidValue, value.error(), std::format("{} must be {}", what, shape), node.line);
    return std::get<Vector>(*value);
}

auto readColor(const Node& node, std::string_view what) -> std::expected<math::Float4, Error>
{
    return readVector<FieldKind::Vec4, math::Float4>(node, what, "an array of 4 numbers (linear red, green, blue, alpha)");
}

auto readSides(const Node& node, std::string_view what) -> std::expected<ui::Sides, Error>
{
    auto value = readVector<FieldKind::Vec4, math::Float4>(node, what, "an array of 4 numbers (left, top, right, bottom)");
    if (!value)
        return std::unexpected{ value.error() };
    return ui::Sides{ value->x, value->y, value->z, value->w };
}

auto readCorners(const Node& node, std::string_view what) -> std::expected<ui::Corners, Error>
{
    auto value = readVector<FieldKind::Vec4, math::Float4>(node, what, "an array of 4 numbers (top left, top right, bottom right, bottom left)");
    if (!value)
        return std::unexpected{ value.error() };
    return ui::Corners{ value->x, value->y, value->z, value->w };
}

// An asset ID, or null for none (0)
auto readAssetId(const Node& node, std::string_view what) -> std::expected<std::uint64_t, Error>
{
    if (node.kind == Node::Kind::Null)
        return 0;
    if (node.kind != Node::Kind::String)
        return makeError(ErrorCode::InvalidValue, std::format("{} must be an asset ID or null", what), node.line);
    return parseId(node, what);
}

// Reads each member of `object` that `readers` names, in the file's order. Each reader takes the member's node.
template<class Readers>
auto readMembers(const Node& object, std::span<const std::string_view> keys, std::string_view what, Readers&& read) -> std::expected<void, Error>
{
    if (auto checked = expectKind(object, Node::Kind::Object, what); !checked)
        return checked;
    if (auto checked = checkKeys(object, keys, what); !checked)
        return checked;
    for (const Node& member : object.items)
    {
        if (auto done = read(member); !done)
            return done;
    }
    return {};
}

// Stores `value` in `target`, or gives its error
template<class T, class U>
auto store(T& target, std::expected<U, Error> value) -> std::expected<void, Error>
{
    if (!value)
        return std::unexpected{ value.error() };
    target = std::move(*value);
    return {};
}

auto readStyleBox(const Node& node, std::string_view name) -> std::expected<ui::StyleBox, Error>
{
    static constexpr auto flatKeys = std::to_array<std::string_view>(
        { "kind", "fillColor", "cornerRadius", "borderWidth", "borderColor", "shadowColor", "shadowSize", "shadowOffset", "contentMargins" });
    static constexpr auto textureKeys = std::to_array<std::string_view>({ "kind", "texture", "sliceMargins", "tint", "contentMargins" });

    const std::string what = std::format("the style box '{}'", name);
    if (auto checked = expectKind(node, Node::Kind::Object, what); !checked)
        return std::unexpected{ checked.error() };
    auto kind = required(node, "kind", Node::Kind::String, what);
    if (!kind)
        return std::unexpected{ kind.error() };

    if ((*kind)->text == "flat")
    {
        ui::FlatStyleBox box;
        auto read = readMembers(node, flatKeys, what, [&](const Node& member) -> std::expected<void, Error> {
            const std::string memberWhat = std::format("'{}' of {}", member.key, what);
            if (member.key == "fillColor")
                return store(box.fillColor, readColor(member, memberWhat));
            else if (member.key == "cornerRadius")
                return store(box.cornerRadius, readCorners(member, memberWhat));
            else if (member.key == "borderWidth")
                return store(box.borderWidth, readFloat(member, memberWhat));
            else if (member.key == "borderColor")
                return store(box.borderColor, readColor(member, memberWhat));
            else if (member.key == "shadowColor")
                return store(box.shadowColor, readColor(member, memberWhat));
            else if (member.key == "shadowSize")
                return store(box.shadowSize, readFloat(member, memberWhat));
            else if (member.key == "shadowOffset")
                return store(box.shadowOffset, (readVector<FieldKind::Vec2, math::Float2>(member, memberWhat, "an array of 2 numbers")));
            else if (member.key == "contentMargins")
                return store(box.contentMargins, readSides(member, memberWhat));
            return {};
        });
        if (!read)
            return std::unexpected{ read.error() };
        return box;
    }
    if ((*kind)->text == "texture")
    {
        ui::TextureStyleBox box;
        auto read = readMembers(node, textureKeys, what, [&](const Node& member) -> std::expected<void, Error> {
            const std::string memberWhat = std::format("'{}' of {}", member.key, what);
            if (member.key == "texture")
            {
                auto id = readAssetId(member, memberWhat);
                if (!id)
                    return std::unexpected{ id.error() };
                box.texture = assets::AssetRef<assets::Texture>{ assets::AssetId{ *id } };
            }
            else if (member.key == "sliceMargins")
                return store(box.sliceMargins, readSides(member, memberWhat));
            else if (member.key == "tint")
                return store(box.tint, readColor(member, memberWhat));
            else if (member.key == "contentMargins")
                return store(box.contentMargins, readSides(member, memberWhat));
            return {};
        });
        if (!read)
            return std::unexpected{ read.error() };
        return box;
    }
    return makeError(ErrorCode::InvalidValue, std::format("the \"kind\" of {} must be \"flat\" or \"texture\"", what), (*kind)->line);
}

auto readProperties(const Node& node, std::string_view what) -> std::expected<ui::ThemeProperties, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "colors", "constants", "font", "fontSize", "styleBoxes" });

    ui::ThemeProperties properties;
    auto read = readMembers(node, keys, what, [&](const Node& member) -> std::expected<void, Error> {
        if (member.key == "font")
        {
            auto id = readAssetId(member, std::format("the font of {}", what));
            if (!id)
                return std::unexpected{ id.error() };
            properties.font = assets::AssetRef<ui::Font>{ assets::AssetId{ *id } };
            return {};
        }
        if (member.key == "fontSize")
        {
            float size = 0.0f;
            if (auto read = store(size, readFloat(member, std::format("the font size of {}", what))); !read)
                return read;
            properties.fontSize = size;
            return {};
        }
        if (auto checked = expectKind(member, Node::Kind::Object, std::format("the \"{}\" of {}", member.key, what)); !checked)
            return checked;
        for (const Node& value : member.items)
        {
            const std::string valueWhat = std::format("'{}' of {}", value.key, what);
            std::expected<void, Error> read;
            if (member.key == "colors")
                read = store(properties.colors[value.key], readColor(value, valueWhat));
            else if (member.key == "constants")
                read = store(properties.constants[value.key], readFloat(value, valueWhat));
            else
                read = store(properties.styleBoxes[value.key], readStyleBox(value, value.key));
            if (!read)
                return read;
        }
        return {};
    });
    if (!read)
        return std::unexpected{ read.error() };
    return properties;
}

// Fails with Cycle when following the bases from an entry comes back to one met before, at the "base" that closes the
// loop (its entry is in the loop); `lines` holds where each entry's "base" is.
auto checkBases(const ui::Theme& theme, const std::map<std::string, std::uint32_t, std::less<>>& lines) -> std::expected<void, Error>
{
    for (const auto& [name, entry] : theme.entries)
    {
        std::set<std::string_view> seen{ name };
        std::string_view currentName = name;
        for (const ui::ThemeEntry* current = &entry; current && !current->base.empty(); current = theme.find(currentName))
        {
            if (!seen.insert(current->base).second)
            {
                const auto line = lines.find(currentName);
                return makeError(ErrorCode::Cycle, std::format("the theme variation '{}' falls back to '{}', which comes back to it", currentName, current->base),
                    line == lines.end() ? 0 : line->second);
            }
            currentName = current->base;
        }
    }
    return {};
}

auto vectorNode(FieldKind kind, const reflect::Value& value) -> Node
{
    auto node = reflect::toNode(kind, value);
    return node ? *std::move(node) : Node{};
}

auto colorNode(const math::Float4& color) -> Node
{
    return vectorNode(FieldKind::Vec4, color);
}

auto sidesNode(const ui::Sides& sides) -> Node
{
    return vectorNode(FieldKind::Vec4, math::Float4{ sides.left, sides.top, sides.right, sides.bottom });
}

auto assetIdNode(std::uint64_t id) -> Node
{
    return id == 0 ? Node{} : Node::makeString(formatId(id));
}

auto floatNode(float value) -> Node
{
    return vectorNode(FieldKind::Float, value);
}

auto styleBoxNode(const ui::StyleBox& box) -> Node
{
    Node node = Node::makeObject();
    if (const auto* flat = std::get_if<ui::FlatStyleBox>(&box))
    {
        const ui::Corners& radius = flat->cornerRadius;
        node.add("kind", Node::makeString("flat"));
        node.add("fillColor", colorNode(flat->fillColor));
        node.add("cornerRadius", vectorNode(FieldKind::Vec4, math::Float4{ radius.topLeft, radius.topRight, radius.bottomRight, radius.bottomLeft }));
        node.add("borderWidth", floatNode(flat->borderWidth));
        node.add("borderColor", colorNode(flat->borderColor));
        node.add("shadowColor", colorNode(flat->shadowColor));
        node.add("shadowSize", floatNode(flat->shadowSize));
        node.add("shadowOffset", vectorNode(FieldKind::Vec2, flat->shadowOffset));
        node.add("contentMargins", sidesNode(flat->contentMargins));
    }
    else
    {
        const auto& texture = std::get<ui::TextureStyleBox>(box);
        node.add("kind", Node::makeString("texture"));
        node.add("texture", assetIdNode(texture.texture.id().value));
        node.add("sliceMargins", sidesNode(texture.sliceMargins));
        node.add("tint", colorNode(texture.tint));
        node.add("contentMargins", sidesNode(texture.contentMargins));
    }
    return node;
}

auto propertiesNode(const ui::ThemeProperties& properties) -> Node
{
    Node node = Node::makeObject();
    if (!properties.colors.empty())
    {
        Node& colors = node.add("colors", Node::makeObject());
        for (const auto& [name, color] : properties.colors)
            colors.add(name, colorNode(color));
    }
    if (!properties.constants.empty())
    {
        Node& constants = node.add("constants", Node::makeObject());
        for (const auto& [name, value] : properties.constants)
            constants.add(name, floatNode(value));
    }
    if (properties.font)
        node.add("font", assetIdNode(properties.font->id().value));
    if (properties.fontSize)
        node.add("fontSize", floatNode(*properties.fontSize));
    if (!properties.styleBoxes.empty())
    {
        Node& boxes = node.add("styleBoxes", Node::makeObject());
        for (const auto& [name, box] : properties.styleBoxes)
            boxes.add(name, styleBoxNode(box));
    }
    return node;
}
}

namespace detail
{
auto readThemeStates(const Node& node, std::string_view what, std::span<const std::string_view> otherKeys) -> std::expected<ui::ThemeStates, Error>
{
    if (auto checked = expectKind(node, Node::Kind::Object, what); !checked)
        return std::unexpected{ checked.error() };
    for (const Node& member : node.items)
    {
        const std::string_view key = member.key;
        if (!std::ranges::contains(stateNames, key) && !std::ranges::contains(otherKeys, key))
            return makeError(ErrorCode::InvalidData, std::format("{} has an unknown key \"{}\"", what, key), member.line);
    }

    ui::ThemeStates states;
    for (std::size_t state = 0; state < stateNames.size(); ++state)
    {
        const Node* stateNode = node.find(stateNames[state]);
        if (!stateNode)
            continue;
        auto properties = readProperties(*stateNode, std::format("the {} state of {}", stateNames[state], what));
        if (!properties)
            return std::unexpected{ properties.error() };
        states.states[state] = std::move(*properties);
    }
    return states;
}

auto themeStatesNode(const ui::ThemeStates& states) -> Node
{
    Node node = Node::makeObject();
    for (std::size_t state = 0; state < stateNames.size(); ++state)
    {
        const ui::ThemeProperties& properties = states.states[state];
        if (!properties.empty())
            node.add(std::string{ stateNames[state] }, propertiesNode(properties));
    }
    return node;
}
}

auto parseTheme(std::string_view text) -> std::expected<ThemeFile, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "type", "id", "version", "types" });
    static constexpr auto baseKey = std::to_array<std::string_view>({ "base" });

    auto root = parseJson(text);
    if (!root)
        return std::unexpected{ root.error() };
    auto header = readHeader(*root, themeType, themeVersion, keys);
    if (!header)
        return std::unexpected{ header.error() };

    ThemeFile file{ .id = header->id };
    std::map<std::string, std::uint32_t, std::less<>> baseLines;
    auto types = optional(*root, "types", Node::Kind::Object);
    if (!types)
        return std::unexpected{ types.error() };
    if (*types)
    {
        for (const Node& entryNode : (*types)->items)
        {
            auto states = readThemeStates(entryNode, std::format("the theme entry '{}'", entryNode.key), baseKey);
            if (!states)
                return std::unexpected{ states.error() };
            ui::ThemeEntry entry{ .properties = std::move(*states) };
            auto base = optional(entryNode, "base", Node::Kind::String);
            if (!base)
                return std::unexpected{ base.error() };
            if (*base)
            {
                entry.base = (*base)->text;
                baseLines[entryNode.key] = (*base)->line;
            }
            file.theme.entries.insert_or_assign(entryNode.key, std::move(entry));
        }
    }
    if (auto checked = checkBases(file.theme, baseLines); !checked)
        return std::unexpected{ checked.error() };
    return file;
}

auto writeTheme(const ThemeFile& file) -> std::expected<std::string, Error>
{
    Node root = writeHeader(themeType, file.id, themeVersion);
    Node& types = root.add("types", Node::makeObject());
    for (const auto& [name, entry] : file.theme.entries)
    {
        Node& entryNode = types.add(name, Node::makeObject());
        if (!entry.base.empty())
            entryNode.add("base", Node::makeString(entry.base));
        for (Node& state : themeStatesNode(entry.properties).items)
        {
            std::string key = state.key;
            entryNode.add(std::move(key), std::move(state));
        }
    }
    return writeJson(root);
}
}
