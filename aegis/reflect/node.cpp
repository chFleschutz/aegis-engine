module aegis.reflect;
import std;
import aegis.math;

namespace aegis::reflect
{
namespace
{
auto componentCount(FieldKind kind) -> std::size_t
{
    switch (kind)
    {
    case FieldKind::Vec2: return 2;
    case FieldKind::Vec3: return 3;
    case FieldKind::Vec4:
    case FieldKind::Quat: return 4;
    default: return 0;
    }
}

auto isNumeric(FieldKind kind) -> bool
{
    return kind == FieldKind::Int || kind == FieldKind::UInt || kind == FieldKind::Float || kind == FieldKind::Double;
}

auto wrongShape(std::string_view expected, const Node& node) -> std::unexpected<Error>
{
    return makeError(ErrorCode::TypeMismatch, std::format("expected {}, got {}", expected, nodeKindName(node.kind)));
}

// An asset or entity reference: an ID, 0 for none, written as null.
auto isReference(FieldKind kind) -> bool
{
    return kind == FieldKind::AssetRef || kind == FieldKind::EntityRef;
}

// JSON has no infinity or NaN; to_chars writes them as "inf" and "nan".
auto finiteNumber(std::string text) -> std::expected<Node, Error>
{
    if (text.contains("inf") || text.contains("nan"))
        return makeError(ErrorCode::OutOfRange, std::format("{} is not a finite number", text));
    return Node::makeNumber(std::move(text));
}

// A vector's or quaternion's components in file order (a quaternion's x y z w); none for a Value of another kind.
auto components(FieldKind kind, const Value& value) -> std::optional<std::array<float, 4>>
{
    switch (kind)
    {
    case FieldKind::Vec2:
        if (const auto* v = std::get_if<math::Float2>(&value))
            return std::array{ v->x, v->y, 0.0f, 0.0f };
        break;
    case FieldKind::Vec3:
        if (const auto* v = std::get_if<math::Float3>(&value))
            return std::array{ v->x, v->y, v->z, 0.0f };
        break;
    case FieldKind::Vec4:
        if (const auto* v = std::get_if<math::Float4>(&value))
            return std::array{ v->x, v->y, v->z, v->w };
        break;
    case FieldKind::Quat:
        if (const auto* v = std::get_if<math::Quat>(&value))
            return std::array{ v->x, v->y, v->z, v->w };
        break;
    default: break;
    }
    return std::nullopt;
}

// The reverse: the Value of kind `kind` (a vector or a quaternion) with the components `c`, in file order.
auto fromComponents(FieldKind kind, const std::array<float, 4>& c) -> Value
{
    switch (kind)
    {
    case FieldKind::Vec2: return math::Float2{ c[0], c[1] };
    case FieldKind::Vec3: return math::Float3{ c[0], c[1], c[2] };
    case FieldKind::Vec4: return math::Float4{ c[0], c[1], c[2], c[3] };
    default: return math::Quat::fromXyzw(c[0], c[1], c[2], c[3]);
    }
}
}

auto Node::makeNumber(double value) -> Node
{
    std::array<char, 64> buffer{};
    auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return makeNumber(std::string{ buffer.data(), result.ptr });
}

auto Node::number() const -> std::optional<double>
{
    if (kind != Kind::Number)
        return std::nullopt;
    double value = 0.0;
    auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        return std::nullopt;
    return value;
}

auto Node::find(std::string_view memberKey) -> Node*
{
    return const_cast<Node*>(std::as_const(*this).find(memberKey));
}

auto Node::find(std::string_view memberKey) const -> const Node*
{
    if (kind != Kind::Object)
        return nullptr;
    auto it = std::ranges::find(items, memberKey, &Node::key);
    return it == items.end() ? nullptr : &*it;
}

auto Node::add(std::string memberKey, Node value) -> Node&
{
    value.key = std::move(memberKey);
    return items.emplace_back(std::move(value));
}

auto Node::set(std::string_view memberKey, Node value) -> Node&
{
    Node* member = find(memberKey);
    if (!member)
        return add(std::string{ memberKey }, std::move(value));
    value.key = std::move(member->key);
    *member = std::move(value);
    return *member;
}

auto Node::push(Node value) -> Node&
{
    return items.emplace_back(std::move(value));
}

auto Node::remove(std::string_view memberKey) -> bool
{
    if (kind != Kind::Object)
        return false;
    return std::erase_if(items, [memberKey](const Node& item) { return item.key == memberKey; }) > 0;
}

auto Node::rename(std::string_view from, std::string to) -> bool
{
    Node* member = find(from);
    if (!member)
        return false;
    member->key = std::move(to);
    return true;
}

auto toNode(FieldKind kind, const Value& value, std::span<const EnumEntry> enumEntries) -> std::expected<Node, Error>
{
    if (isReference(kind))
    {
        if (auto* id = std::get_if<std::uint64_t>(&value); id && *id == 0)
            return Node{};
    }

    // A vector or a quaternion: an array of its components, each written as a Float field's value.
    if (const std::size_t count = componentCount(kind); count > 0)
    {
        const auto values = components(kind, value);
        if (!values)
            return makeError(ErrorCode::TypeMismatch, std::format("the value is not a {}", kindName(kind)));
        Node array = Node::makeArray();
        for (const float component : std::span{ *values }.first(count))
        {
            auto number = toNode(FieldKind::Float, Value{ component });
            if (!number)
                return number;
            array.push(std::move(*number));
        }
        return array;
    }

    auto text = toText(kind, value, enumEntries);
    if (!text)
        return std::unexpected{ text.error() };

    switch (kind)
    {
    case FieldKind::Bool: return Node::makeBool(*text == "true");
    case FieldKind::Int:
    case FieldKind::UInt:
    case FieldKind::Float:
    case FieldKind::Double: return finiteNumber(std::move(*text));
    case FieldKind::String:
    case FieldKind::Enum:
    case FieldKind::AssetRef:
    case FieldKind::EntityRef: return Node::makeString(std::move(*text));
    case FieldKind::Vec2:
    case FieldKind::Vec3:
    case FieldKind::Vec4:
    case FieldKind::Quat: break; // Written above
    }
    return makeError(ErrorCode::TypeMismatch, "unknown field kind");
}

auto fromNode(FieldKind kind, const Node& node, std::span<const EnumEntry> enumEntries) -> std::expected<Value, Error>
{
    if (kind == FieldKind::Bool)
    {
        if (node.kind != Node::Kind::Bool)
            return wrongShape("true or false", node);
        return Value{ node.boolean };
    }

    if (isNumeric(kind))
    {
        if (node.kind != Node::Kind::Number)
            return wrongShape("a number", node);
        return fromText(kind, node.text, enumEntries);
    }

    if (const std::size_t count = componentCount(kind); count > 0)
    {
        const auto expected = std::format("an array of {} numbers", count);
        if (node.kind != Node::Kind::Array || node.items.size() != count)
            return wrongShape(expected, node);
        std::array<float, 4> values{};
        for (std::size_t i = 0; i < count; ++i)
        {
            const Node& item = node.items[i];
            if (item.kind != Node::Kind::Number)
                return wrongShape(expected, item);
            auto component = fromText(FieldKind::Float, item.text);
            if (!component)
                return component;
            values[i] = std::get<float>(*component);
        }
        return fromComponents(kind, values);
    }

    const std::string_view idName = kind == FieldKind::AssetRef ? "an asset ID" : "an entity ID";
    if (isReference(kind) && node.kind == Node::Kind::Null)
        return Value{ std::uint64_t{ 0 } };
    if (node.kind != Node::Kind::String)
        return wrongShape(isReference(kind) ? std::format("{} or null", idName) : "a string", node);
    if (isReference(kind) && node.text.empty())
        return makeError(ErrorCode::ParseError, std::format("{} is 16 lowercase hex digits (null for none)", idName));
    return fromText(kind, node.text, enumEntries);
}
}
