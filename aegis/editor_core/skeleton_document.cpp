module aegis.editor.core;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;

namespace aegis::editor
{
namespace
{
// The drag step of a socket's translation and scale: a model's units are often centimetres (the Fox's), so a step of a
// hundredth would barely move it.
constexpr double offsetStep{ 0.1 };
}

SkeletonDocument::SkeletonDocument(std::uint64_t skeleton, std::uint64_t model, std::string path, std::string key, std::vector<assets::Socket> sockets) :
    m_asset{ skeleton },
    m_model{ model },
    m_path{ std::move(path) },
    m_key{ std::move(key) },
    m_sockets{ sockets },
    m_saved{ std::move(sockets) }
{
}

auto SkeletonDocument::fileName() const -> std::string_view
{
    const auto slash = m_path.rfind('/');
    return slash == std::string::npos ? std::string_view{ m_path } : std::string_view{ m_path }.substr(slash + 1);
}

auto SkeletonDocument::sidecarName() const -> std::string
{
    return std::format("{}.meta", fileName());
}

auto SkeletonDocument::socket(std::string_view name) const -> const assets::Socket*
{
    const auto found = std::ranges::find(m_sockets, name, &assets::Socket::name);
    return found == m_sockets.end() ? nullptr : &*found;
}

auto SkeletonDocument::setSockets(std::vector<assets::Socket> sockets) -> bool
{
    if (sockets == m_sockets)
        return false;
    m_sockets = std::move(sockets);
    return true;
}

auto SkeletonDocument::dirty() const -> bool
{
    return !m_removed && m_sockets != m_saved;
}

void SkeletonDocument::markSaved()
{
    m_saved = m_sockets;
}

auto SkeletonDocument::reload(std::vector<assets::Socket> sockets) -> bool
{
    const bool keep = dirty();
    m_removed = false;
    if (!keep)
        m_sockets = sockets;
    m_saved = std::move(sockets);
    return keep;
}

auto SkeletonDocument::revert() -> bool
{
    if (!dirty())
        return false;
    m_sockets = m_saved;
    return true;
}

auto SkeletonDocument::markRemoved() -> bool
{
    const bool dropped = dirty();
    m_sockets = m_saved;
    m_removed = true;
    return dropped;
}

void SkeletonDocument::writeTo(assets::Sidecar& sidecar) const
{
    if (m_sockets.empty())
        sidecar.partSockets.erase(m_key);
    else
        sidecar.partSockets.insert_or_assign(m_key, m_sockets);
}

auto SkeletonDocuments::open(std::uint64_t skeleton, std::uint64_t model, std::string path, std::string key, std::vector<assets::Socket> sockets)
    -> SkeletonDocument&
{
    if (auto* document = find(skeleton))
        return *document;
    return m_documents.try_emplace(skeleton, skeleton, model, std::move(path), std::move(key), std::move(sockets)).first->second;
}

auto SkeletonDocuments::find(std::uint64_t skeleton) -> SkeletonDocument*
{
    const auto found = m_documents.find(skeleton);
    return found == m_documents.end() ? nullptr : &found->second;
}

auto SkeletonDocuments::find(std::uint64_t skeleton) const -> const SkeletonDocument*
{
    const auto found = m_documents.find(skeleton);
    return found == m_documents.end() ? nullptr : &found->second;
}

auto SkeletonDocuments::all() -> std::vector<SkeletonDocument*>
{
    std::vector<SkeletonDocument*> documents;
    for (auto& [asset, document] : m_documents)
        documents.push_back(&document);
    return documents;
}

auto SkeletonDocuments::dirty() const -> bool
{
    return std::ranges::any_of(m_documents, [](const auto& entry) { return entry.second.dirty(); });
}

auto SkeletonDocuments::unsaved() -> std::vector<SkeletonDocument*>
{
    std::vector<SkeletonDocument*> documents;
    for (auto& [asset, document] : m_documents)
    {
        if (document.dirty())
            documents.push_back(&document);
    }
    return documents;
}

auto SkeletonDocuments::unsaved() const -> std::vector<const SkeletonDocument*>
{
    std::vector<const SkeletonDocument*> documents;
    for (const auto& [asset, document] : m_documents)
    {
        if (document.dirty())
            documents.push_back(&document);
    }
    return documents;
}

auto SkeletonDocuments::revert() -> std::vector<std::uint64_t>
{
    std::vector<std::uint64_t> reverted;
    for (auto& [asset, document] : m_documents)
    {
        if (document.revert())
            reverted.push_back(asset);
    }
    return reverted;
}

auto checkSocketName(std::span<const assets::Socket> sockets, std::string_view name, std::optional<std::size_t> index) -> std::expected<void, Error>
{
    if (name.empty())
        return makeError(ErrorCode::InvalidName, "a socket needs a name");
    for (std::size_t i = 0; i < sockets.size(); ++i)
    {
        if (i != index && sockets[i].name == name)
            return makeError(ErrorCode::InvalidName, std::format("the skeleton has a socket called '{}' already", name));
    }
    return {};
}

auto newSocketName(std::span<const assets::Socket> sockets) -> std::string
{
    const auto taken = [sockets](std::string_view name) { return std::ranges::contains(sockets, name, &assets::Socket::name); };
    std::string name{ "Socket" };
    for (int number = 1; taken(name); ++number)
        name = std::format("Socket {}", number);
    return name;
}

auto socketOffsetType() -> reflect::TypeInfo
{
    reflect::TypeInfo type{ .name = "Socket", .category = reflect::TypeCategory::Settings, .type = typeid(assets::Socket) };
    const auto socketOf = [](const void* object) -> const assets::Socket& { return *static_cast<const assets::Socket*>(object); };
    // What a click on an axis strip resets to: a new socket's offset, whose scale is 1
    type.construct = [] { return std::make_shared<assets::Socket>(); };
    type.fields.push_back({
        .name = "translation",
        .kind = reflect::FieldKind::Vec3,
        .meta = { .step = offsetStep },
        .getter = [socketOf](const void* object) { return reflect::Value{ socketOf(object).translation }; },
    });
    type.fields.push_back({
        .name = "rotation",
        .kind = reflect::FieldKind::Quat,
        .getter = [socketOf](const void* object) { return reflect::Value{ socketOf(object).rotation }; },
    });
    type.fields.push_back({
        .name = "scale",
        .kind = reflect::FieldKind::Vec3,
        .meta = { .step = offsetStep },
        .getter = [socketOf](const void* object) { return reflect::Value{ socketOf(object).scale }; },
    });
    return type;
}
}
