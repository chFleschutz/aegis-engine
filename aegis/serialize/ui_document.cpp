module aegis.serialize;
import std;
import aegis.reflect;
import aegis.ui;

namespace aegis::serialize
{
namespace
{
using reflect::Node;
using namespace detail;

constexpr std::string_view uiDocumentType{ "UiDocument" };

using TypeVersions = std::map<const reflect::TypeInfo*, std::uint32_t>;

auto readControl(const Node& node, const reflect::TypeRegistry& types, const TypeVersions& versions) -> std::expected<UiControl, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "id", "name", "type", "fields", "themeOverrides", "children" });
    if (auto checked = expectKind(node, Node::Kind::Object, "a control"); !checked)
        return std::unexpected{ checked.error() };
    if (auto checked = checkKeys(node, keys, "a control"); !checked)
        return std::unexpected{ checked.error() };

    UiControl control{ .line = node.line };
    auto idNode = required(node, "id", Node::Kind::String, "a control");
    if (!idNode)
        return std::unexpected{ idNode.error() };
    auto id = parseId(**idNode, "a control's \"id\"");
    if (!id)
        return std::unexpected{ id.error() };
    control.id = *id;

    auto name = required(node, "name", Node::Kind::String, "a control");
    if (!name)
        return std::unexpected{ name.error() };
    control.name = (*name)->text;

    auto typeNode = required(node, "type", Node::Kind::String, "a control");
    if (!typeNode)
        return std::unexpected{ typeNode.error() };
    const std::string& typeName = (*typeNode)->text;
    control.type = types.find(typeName);
    if (!control.type)
        return makeError(ErrorCode::UnknownType, std::format("no control type named '{}' is registered", typeName), (*typeNode)->line);
    if (control.type->category != reflect::TypeCategory::Control)
        return makeError(ErrorCode::InvalidData, std::format("'{}' is registered, but not as a control", typeName), (*typeNode)->line);
    auto version = versions.find(control.type);
    if (version == versions.end())
        return makeError(ErrorCode::InvalidData, std::format("'{}' is missing from the header's \"types\"", typeName), (*typeNode)->line);

    auto fields = optional(node, "fields", Node::Kind::Object);
    if (!fields)
        return std::unexpected{ fields.error() };
    Node none = Node::makeObject(); // Left out: every field keeps its default, after the type's migrations
    none.line = node.line;
    auto read = readComponent(*control.type, version->second, *fields ? **fields : none);
    if (!read)
        return std::unexpected{ read.error() };
    control.fields = std::move(read->fields);

    auto overrides = optional(node, "themeOverrides", Node::Kind::Object);
    if (!overrides)
        return std::unexpected{ overrides.error() };
    if (*overrides)
    {
        auto states = readThemeStates(**overrides, std::format("the theme overrides of '{}'", control.name));
        if (!states)
            return std::unexpected{ states.error() };
        control.themeOverrides = std::move(*states);
    }

    auto children = optional(node, "children", Node::Kind::Array);
    if (!children)
        return std::unexpected{ children.error() };
    if (*children)
    {
        for (const Node& childNode : (*children)->items)
        {
            auto child = readControl(childNode, types, versions);
            if (!child)
                return std::unexpected{ child.error() };
            control.children.push_back(std::move(*child));
        }
    }
    return control;
}

// The checks that make a control path name at most one control: every control ID is set and used once in the document
// (`ids` holds those seen so far), and every name is set, has no '/' and is used once among its siblings.
auto checkIdentity(const UiControl& control, std::unordered_set<std::uint64_t>& ids) -> std::expected<void, Error>
{
    if (control.id == 0)
        return makeError(ErrorCode::InvalidData, std::format("the control '{}' has no control ID", control.name), control.line);
    if (!ids.insert(control.id).second)
        return makeError(ErrorCode::DuplicateControl, std::format("the control ID {} is used twice", formatId(control.id)), control.line);
    if (control.name.empty())
        return makeError(ErrorCode::InvalidData, std::format("the control {} has no name", formatId(control.id)), control.line);
    if (control.name.contains('/'))
        return makeError(ErrorCode::InvalidData, std::format("the name '{}' contains '/', which separates control paths", control.name), control.line);

    std::unordered_set<std::string_view> names;
    for (const UiControl& child : control.children)
    {
        if (auto checked = checkIdentity(child, ids); !checked)
            return checked;
        if (!names.insert(child.name).second)
            return makeError(ErrorCode::DuplicateControl, std::format("two children of '{}' are named '{}'", control.name, child.name), child.line);
    }
    return {};
}

void collectTypes(const UiControl& control, std::map<std::string, std::uint32_t>& versions)
{
    versions.emplace(control.type->name, control.type->version);
    for (const UiControl& child : control.children)
        collectTypes(child, versions);
}

auto controlNode(const UiControl& control) -> Node
{
    Node node = Node::makeObject();
    node.add("id", Node::makeString(formatId(control.id)));
    node.add("name", Node::makeString(control.name));
    node.add("type", Node::makeString(control.type->name));
    node.add("fields", orderedFields(SceneComponent{ .type = control.type, .fields = control.fields }));
    if (!control.themeOverrides.empty())
        node.add("themeOverrides", themeStatesNode(control.themeOverrides));
    Node& children = node.add("children", Node::makeArray());
    for (const UiControl& child : control.children)
        children.push(controlNode(child));
    return node;
}

// saveControl without its identity check, which runs once on the whole subtree.
auto captureControl(const ui::Control& control, const reflect::TypeRegistry& types) -> std::expected<UiControl, Error>
{
    const reflect::TypeInfo* type = types.find(std::type_index{ typeid(control) });
    if (!type || type->category != reflect::TypeCategory::Control)
        return makeError(ErrorCode::UnknownType, std::format("the control '{}' is of a type that is not registered as a control", control.name()));
    auto fields = saveFields(*type, dynamic_cast<const void*>(&control));
    if (!fields)
        return std::unexpected{ fields.error() };

    UiControl saved{
        .id = control.id().value, .name = control.name(), .type = type, .fields = std::move(fields->fields), .themeOverrides = control.themeOverrides()
    };
    for (const auto& child : control.children())
    {
        auto savedChild = captureControl(*child, types);
        if (!savedChild)
            return std::unexpected{ savedChild.error() };
        saved.children.push_back(std::move(*savedChild));
    }
    return saved;
}
}

auto instantiateControl(const UiControl& control, const reflect::TypeRegistry& types) -> std::expected<std::unique_ptr<ui::Control>, Error>
{
    const auto* factory = control.type->attachment<ui::ControlFactory>();
    if (!factory)
        return makeError(ErrorCode::UnknownType, std::format("the control type '{}' cannot be created by name", control.type->name), control.line);
    std::unique_ptr<ui::Control> created = factory->create();
    created->setId(ui::ControlId{ control.id });
    created->setName(control.name);
    created->themeOverrides() = control.themeOverrides;

    // The fields' accessors take the registered type, which the factory created: the most derived object
    void* object = dynamic_cast<void*>(created.get());
    for (const reflect::FieldInfo& field : control.type->fields)
    {
        const Node* value = control.fields.find(field.name);
        if (!value)
            continue;
        const std::uint32_t line = value->line > 0 ? value->line : control.line;
        auto read = reflect::fromNode(field.kind, *value, field.enumEntries);
        if (!read)
            return makeError(ErrorCode::InvalidValue, read.error(), std::format("bad value for '{}.{}'", control.type->name, field.name), line);
        if (auto set = field.setter(object, *read); !set)
            return makeError(ErrorCode::InvalidValue, set.error(), std::format("bad value for '{}.{}'", control.type->name, field.name), line);
    }

    for (const UiControl& savedChild : control.children)
    {
        auto child = instantiateControl(savedChild, types);
        if (!child)
            return std::unexpected{ child.error() };
        created->addChild(std::move(*child));
    }
    return created;
}

auto saveControl(const ui::Control& control, const reflect::TypeRegistry& types) -> std::expected<UiControl, Error>
{
    auto saved = captureControl(control, types);
    if (!saved)
        return std::unexpected{ saved.error() };
    std::unordered_set<std::uint64_t> ids;
    if (auto checked = checkIdentity(*saved, ids); !checked)
        return std::unexpected{ checked.error() };
    return saved;
}

auto parseUiDocument(std::string_view text, const reflect::TypeRegistry& types) -> std::expected<UiDocument, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "type", "id", "version", "types", "root" });

    auto root = parseJson(text);
    if (!root)
        return std::unexpected{ root.error() };
    auto header = readHeader(*root, uiDocumentType, uiDocumentVersion, keys);
    if (!header)
        return std::unexpected{ header.error() };

    auto typeTable = required(*root, "types", Node::Kind::Object, "the UI document");
    if (!typeTable)
        return std::unexpected{ typeTable.error() };
    TypeVersions versions;
    for (const Node& entry : (*typeTable)->items)
    {
        const reflect::TypeInfo* info = types.find(entry.key);
        if (!info)
            return makeError(ErrorCode::UnknownType, std::format("no control type named '{}' is registered", entry.key), entry.line);
        if (info->category != reflect::TypeCategory::Control)
            return makeError(ErrorCode::InvalidData, std::format("'{}' is registered, but not as a control", entry.key), entry.line);
        auto typeVersion = parseVersion(entry, std::format("the version of '{}'", entry.key));
        if (!typeVersion)
            return std::unexpected{ typeVersion.error() };
        if (!versions.emplace(info, *typeVersion).second)
            return makeError(ErrorCode::InvalidData, std::format("'{}' is listed twice in \"types\"", info->name), entry.line);
    }

    auto rootNode = required(*root, "root", Node::Kind::Object, "the UI document");
    if (!rootNode)
        return std::unexpected{ rootNode.error() };
    auto control = readControl(**rootNode, types, versions);
    if (!control)
        return std::unexpected{ control.error() };

    UiDocument document{ .id = header->id, .root = std::move(*control) };
    std::unordered_set<std::uint64_t> ids;
    if (auto checked = checkIdentity(document.root, ids); !checked)
        return std::unexpected{ checked.error() };
    return document;
}

auto writeUiDocument(const UiDocument& document) -> std::expected<std::string, Error>
{
    std::map<std::string, std::uint32_t> typeVersions;
    collectTypes(document.root, typeVersions);

    Node root = writeHeader(uiDocumentType, document.id, uiDocumentVersion);
    Node& table = root.add("types", Node::makeObject());
    for (const auto& [name, version] : typeVersions)
        table.add(name, Node::makeNumber(std::to_string(version)));
    root.add("root", controlNode(document.root));
    return writeJson(root);
}

auto instantiate(const UiDocument& document, const reflect::TypeRegistry& types) -> std::expected<ui::ControlTree, Error>
{
    auto root = instantiateControl(document.root, types);
    if (!root)
        return std::unexpected{ root.error() };
    return ui::ControlTree{ std::move(*root) };
}

auto saveUiDocument(const ui::ControlTree& tree, const reflect::TypeRegistry& types, std::uint64_t id) -> std::expected<UiDocument, Error>
{
    auto root = saveControl(tree.root(), types);
    if (!root)
        return std::unexpected{ root.error() };
    return UiDocument{ .id = id, .root = std::move(*root) };
}
}
