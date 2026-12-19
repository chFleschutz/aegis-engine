module;
#include <cassert>

module aegis.render_graph;
import std;

namespace aegis::render_graph
{
auto scopedName(std::string_view scope, std::string_view name) -> std::string
{
    return std::format("{}/{}", scope, name);
}

auto ResourceDeclarations::beginPass(std::string_view name) -> std::uint32_t
{
    m_passNames.emplace_back();
    m_passScopes.push_back(m_scope);
    m_passFirstEntries.push_back(static_cast<std::uint32_t>(m_entries.size()));
    const auto pass = passCount() - 1;
    setPassName(pass, name);
    return pass;
}

auto ResourceDeclarations::setPassName(std::uint32_t pass, std::string_view name) -> void
{
    const auto scope = m_passScopes[pass];
    m_passNames[pass] = scope && !name.empty() ? scopedName(m_scopes[*scope].name, name) : std::string{ name };
}

auto ResourceDeclarations::beginScope(std::string_view name, std::optional<rhi::Extent2D> extent) -> std::uint32_t
{
    assert(!m_scope && "Frame graph scopes don't nest: end the current one first");
    assert(!name.empty() && !name.contains('/') && "A frame graph scope's name is not empty and has no '/'");
    assert(!findScope(name) && "Each frame graph scope's name is used once");
    m_scopes.push_back({ .name = std::string{ name }, .extent = extent });
    m_scope = static_cast<std::uint32_t>(m_scopes.size() - 1);
    return *m_scope;
}

auto ResourceDeclarations::endScope() -> void
{
    assert(m_scope && "No frame graph scope to end");
    m_scope.reset();
}

auto ResourceDeclarations::findScope(std::string_view name) const -> std::optional<std::uint32_t>
{
    const auto found = std::ranges::find(m_scopes, name, &Scope::name);
    if (found == m_scopes.end())
        return std::nullopt;
    return static_cast<std::uint32_t>(found - m_scopes.begin());
}

auto ResourceDeclarations::add(std::string_view name, Access access, Info info, std::optional<Access> leftAs) -> ResourceId
{
    assert(!m_passNames.empty() && "Declare resources after beginPass");
    // A reference keeps its name, resolved at compile time; what a scoped pass creates gets the scope's name.
    const auto scope = m_passScopes.back();
    const bool scoped = scope && !std::holds_alternative<Reference>(info);
    m_entries.push_back({
        .name = scoped ? scopedName(m_scopes[*scope].name, name) : std::string{ name },
        .access = access,
        .info = std::move(info),
        .leftAs = leftAs,
        .pass = passCount() - 1,
        .scope = scope,
    });
    return { static_cast<std::uint32_t>(m_entries.size() - 1) };
}

auto ResourceDeclarations::addTexture(std::string_view name, Access access, const TextureDesc& desc, std::optional<Access> leftAs)
    -> ResourceId
{
    return add(name, access, desc, leftAs);
}

auto ResourceDeclarations::addBuffer(std::string_view name, Access access, const BufferDesc& desc) -> ResourceId
{
    return add(name, access, desc);
}

auto ResourceDeclarations::importTexture(std::string_view name, Access access, const ImportedTextureDesc& desc) -> ResourceId
{
    return add(name, access, desc);
}

auto ResourceDeclarations::importBuffer(std::string_view name, Access access, const ImportedBufferDesc& desc) -> ResourceId
{
    return add(name, access, desc);
}

auto ResourceDeclarations::addReference(std::string_view name, Access access, std::optional<Access> leftAs) -> ResourceId
{
    return add(name, access, Reference{}, leftAs);
}

auto ResourceDeclarations::addHistoryReference(std::string_view name, Access access) -> ResourceId
{
    return add(name, access, Reference{ .previous = true });
}

namespace
{
auto isWriting(const ResourceDeclarations::Entry& entry) -> bool
{
    return detail::isWrite(entry.access.usage) || !std::holds_alternative<ResourceDeclarations::Reference>(entry.info);
}

auto declaredBy(const ResourceDeclarations& declarations, std::uint32_t pass, bool writes) -> std::vector<ResourceId>
{
    std::vector<ResourceId> handles;
    const auto first = declarations.passFirstEntry(pass);
    const auto entries = declarations.entriesOf(pass);
    for (std::uint32_t i = 0; i < entries.size(); ++i)
    {
        if (isWriting(entries[i]) == writes)
            handles.push_back({ first + i });
    }
    return handles;
}
}

auto ResourceDeclarations::entriesOf(std::uint32_t pass) const -> std::span<const Entry>
{
    const auto first = m_passFirstEntries[pass];
    const auto end = pass + 1 < passCount() ? m_passFirstEntries[pass + 1] : static_cast<std::uint32_t>(m_entries.size());
    return std::span{ m_entries }.subspan(first, end - first);
}

auto ResourceDeclarations::reads(std::uint32_t pass) const -> std::vector<ResourceId>
{
    return declaredBy(*this, pass, false);
}

auto ResourceDeclarations::writes(std::uint32_t pass) const -> std::vector<ResourceId>
{
    return declaredBy(*this, pass, true);
}

auto ResourceDeclarations::find(std::string_view name) const -> std::optional<ResourceId>
{
    const auto found = std::ranges::find_if(m_entries, [name](const Entry& entry) {
        return entry.name == name && !std::holds_alternative<Reference>(entry.info);
    });
    if (found == m_entries.end())
        return std::nullopt;
    return ResourceId{ static_cast<std::uint32_t>(found - m_entries.begin()) };
}

auto ResourceDeclarations::describe() const -> std::vector<ResourceDescription>
{
    std::vector<ResourceDescription> descriptions;
    descriptions.reserve(m_entries.size());
    for (const auto& entry : m_entries)
    {
        auto& description = descriptions.emplace_back(ResourceDescription{
            .name = entry.name,
            .kind = ResourceDescription::Kind::Reference,
            .access = entry.access,
        });
        if (const auto* texture = std::get_if<TextureDesc>(&entry.info))
        {
            description.kind = ResourceDescription::Kind::Texture;
            description.format = texture->format;
            description.texture = *texture;
        }
        else if (const auto* importedTexture = std::get_if<ImportedTextureDesc>(&entry.info))
        {
            description.kind = ResourceDescription::Kind::Texture;
            description.format = importedTexture->format;
            description.imported = true;
        }
        else if (const auto* buffer = std::get_if<BufferDesc>(&entry.info))
        {
            description.kind = ResourceDescription::Kind::Buffer;
            description.buffer = *buffer;
        }
        else if (std::holds_alternative<ImportedBufferDesc>(entry.info))
        {
            description.kind = ResourceDescription::Kind::Buffer;
            description.imported = true;
        }
    }
    return descriptions;
}
}

namespace aegis::render_graph::detail
{
namespace
{
// Passes are named once constructed; a hand-built set of declarations may leave them unnamed.
auto passLabel(const ResourceDeclarations& declarations, std::uint32_t pass) -> std::string
{
    const auto name = declarations.passName(pass);
    return name.empty() ? std::format("#{}", pass) : std::string{ name };
}

// The entry indices of the pass's declarations: its reads, then its writes, each in declaration order.
auto accessesOf(const ResourceDeclarations& declarations, std::uint32_t pass) -> std::vector<std::uint32_t>
{
    const auto first = declarations.passFirstEntry(pass);
    const auto entries = declarations.entriesOf(pass);
    std::vector<std::uint32_t> indices;
    indices.reserve(entries.size());
    for (const bool writes : { false, true })
    {
        for (std::uint32_t i = 0; i < entries.size(); ++i)
        {
            if (isWriting(entries[i]) == writes)
                indices.push_back(first + i);
        }
    }
    return indices;
}

auto invalid(std::string message) -> std::unexpected<Error>
{
    return makeError(ErrorCode::InvalidGraph, std::move(message));
}

// The one access that covers both of a pass's accesses to a resource, or none: two of one kind join their stages. Two
// attachment writes of other layers are one of the whole image, whose state is tracked as one.
auto mergedUsage(Access first, Access second) -> std::optional<Access>
{
    const auto stages = first.stages | second.stages;
    if (first.usage == second.usage)
        return Access{ first.usage, stages, first.layer == second.layer ? first.layer : std::nullopt };
    const auto isStorage = [](Access access) { return access.usage == Usage::StorageRead || access.usage == Usage::StorageWrite; };
    if (isStorage(first) && isStorage(second))
        return Access{ Usage::StorageWrite, stages }; // rhi::Access::StorageWrite includes reads
    return std::nullopt;
}
}

auto compilePlan(const ResourceDeclarations& declarations) -> std::expected<GraphPlan, Error>
{
    const auto entries = declarations.entries();
    const auto count = static_cast<std::uint32_t>(entries.size());
    const auto isReference = [&](std::uint32_t i) { return std::holds_alternative<ResourceDeclarations::Reference>(entries[i].info); };
    const auto pass = [&](std::uint32_t entry) { return passLabel(declarations, entries[entry].pass); };

    GraphPlan plan;
    plan.entries.resize(count);
    auto& planned = plan.entries;

    // Created names are unique; every reference finds its creator.
    std::unordered_map<std::string_view, std::uint32_t> creators;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (isReference(i))
            continue;
        planned[i].target = i;
        const auto [existing, inserted] = creators.try_emplace(entries[i].name, i);
        if (!inserted)
        {
            return invalid(std::format("Frame graph resource '{}' is created by both pass '{}' and pass '{}'",
                entries[i].name, pass(existing->second), pass(i)));
        }
    }
    const auto scopes = declarations.scopes();
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (!isReference(i))
            continue;
        // A name with a '/' is a full name (scope names have none) and resolves as written. A scoped pass's other
        // references find its scope's resource first, then an unscoped one.
        const auto& name = entries[i].name;
        auto creator = creators.end();
        if (const auto scope = entries[i].scope; scope && !name.contains('/'))
            creator = creators.find(scopedName(scopes[*scope].name, name));
        if (creator == creators.end())
            creator = creators.find(name);
        if (creator == creators.end())
        {
            return invalid(std::format("Frame graph resource '{}' is referenced by pass '{}' but never created",
                entries[i].name, pass(i)));
        }
        planned[i].target = creator->second;
    }

    // The previous frame's image exists only for a history pair, and passes only read it.
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto* reference = std::get_if<ResourceDeclarations::Reference>(&entries[i].info);
        if (!reference || !reference->previous)
            continue;
        const auto* texture = std::get_if<TextureDesc>(&entries[planned[i].target].info);
        if (!texture || texture->lifetime != Lifetime::History)
        {
            return invalid(std::format("Pass '{}' reads the previous frame's '{}', which is not a texture created with Lifetime::History",
                pass(i), entries[i].name));
        }
        if (isWrite(entries[i].access.usage))
        {
            return invalid(std::format("Pass '{}' accesses the previous frame's '{}' with {}, which writes it",
                pass(i), entries[i].name, usageName(entries[i].access)));
        }
        planned[i].previous = true;
    }

    // An access must be one its resource supports.
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto& created = entries[planned[i].target].info;
        const auto isBuffer = std::holds_alternative<BufferDesc>(created) || std::holds_alternative<ImportedBufferDesc>(created);
        planned[i].kind = isBuffer ? ResourceKind::Buffer : ResourceKind::Image;
        if (isBuffer ? !supportsBuffer(entries[i].access.usage) : !supportsImage(entries[i].access.usage))
        {
            return invalid(std::format("Pass '{}' accesses {} '{}' with {}, which only {} support", pass(i),
                isBuffer ? "buffer" : "texture", entries[i].name, usageName(entries[i].access), isBuffer ? "textures" : "buffers"));
        }
        // Only a texture has a layout to leave in another state; a buffer's next barrier starts from its declared access.
        if (const auto leftAs = entries[i].leftAs; leftAs && (isBuffer || !supportsImage(leftAs->usage)))
        {
            return invalid(std::format("Pass '{}' leaves {} '{}' as {}, which only a texture can be left as, with a texture usage",
                pass(i), isBuffer ? "buffer" : "texture", entries[i].name, usageName(*leftAs)));
        }
        // A layer is a view the pool makes of a texture it creates; what the pass leaves the texture in, and an
        // imported texture's states, are the whole image's.
        if (entries[i].access.layer && !std::holds_alternative<TextureDesc>(created))
        {
            return invalid(std::format("Pass '{}' writes one layer of '{}', which is not a texture the graph creates",
                pass(i), entries[i].name));
        }
        const auto* imported = std::get_if<ImportedTextureDesc>(&entries[i].info);
        if ((entries[i].leftAs && entries[i].leftAs->layer) || (imported && ((imported->before && imported->before->layer) || imported->after.layer)))
        {
            return invalid(std::format("Pass '{}' names a layer of '{}' in a state it leaves or imports it in: only an access names one",
                pass(i), entries[i].name));
        }
    }

    // The CPU reads a buffer after the GPU wrote it: a per-frame buffer the graph creates, which the GPU accesses
    // no more after the read and the CPU doesn't write.
    std::vector<std::optional<std::uint32_t>> hostReadBy(count); // Per created entry: its first HostRead declaration
    std::vector<std::optional<std::uint32_t>> hostWrittenBy(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto target = planned[i].target;
        const auto access = entries[i].access;
        if (access.usage == Usage::HostRead)
        {
            const auto* buffer = std::get_if<BufferDesc>(&entries[target].info);
            if (!buffer || !buffer->perFrame)
            {
                return invalid(std::format("Pass '{}' reads '{}' from the host, which is not a per-frame buffer the graph creates",
                    pass(i), entries[target].name));
            }
            hostReadBy[target] = hostReadBy[target].value_or(i);
        }
        else if (access.usage == Usage::HostWrite)
        {
            hostWrittenBy[target] = hostWrittenBy[target].value_or(i);
        }
        else if (const auto read = hostReadBy[target])
        {
            return invalid(std::format("Pass '{}' accesses buffer '{}' with {} after pass '{}' reads it from the host",
                pass(i), entries[target].name, usageName(access), pass(*read)));
        }
        if (hostReadBy[target] && hostWrittenBy[target])
        {
            return invalid(std::format("Buffer '{}' is both written from the host, by pass '{}', and read from it, by pass '{}'",
                entries[target].name, pass(*hostWrittenBy[target]), pass(*hostReadBy[target])));
        }
    }

    // Order the passes by what they read and write. The previous frame's image is another one than this
    // frame's passes write: reading it orders nothing.
    std::vector<EntryDecl> entryDecls(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (isReference(i))
            entryDecls[i].referenceTo = planned[i].target;
    }
    std::vector<PassDecl> passDecls(declarations.passCount());
    for (std::uint32_t p = 0; p < passDecls.size(); ++p)
    {
        const auto first = declarations.passFirstEntry(p);
        const auto passEntries = declarations.entriesOf(p);
        for (std::uint32_t i = 0; i < passEntries.size(); ++i)
        {
            if (isWriting(passEntries[i]))
                passDecls[p].writes.push_back(first + i);
            else if (!planned[first + i].previous)
                passDecls[p].reads.push_back(first + i);
        }
    }
    auto order = sortPasses(passDecls, entryDecls);
    if (!order)
        return invalid(std::move(order.error()));
    plan.order = std::move(*order);

    // Every access contributes usage flags to the resource it touches.
    for (std::uint32_t i = 0; i < count; ++i)
    {
        auto& created = planned[planned[i].target];
        if (planned[i].kind == ResourceKind::Image)
        {
            created.imageUsage = created.imageUsage | toImageUsage(entries[i].access.usage);
            if (const auto leftAs = entries[i].leftAs)
                created.imageUsage = created.imageUsage | toImageUsage(leftAs->usage);
        }
        else
            created.bufferUsage = created.bufferUsage | toBufferUsage(entries[i].access.usage);
        created.hostWritten = created.hostWritten || entries[i].access.usage == Usage::HostWrite;
        created.hostRead = created.hostRead || entries[i].access.usage == Usage::HostRead;
    }
    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (const auto* texture = std::get_if<TextureDesc>(&entries[i].info))
            planned[i].imageUsage = planned[i].imageUsage | texture->usage;
    }

    // A pass's barriers are all recorded together before it runs, so it accesses each image or buffer once: two accesses
    // of one kind merge, with the stages of both, and a storage read and write merge into the write, which includes the
    // read; other pairs can't be one state.
    std::vector<std::vector<PassAccess>> accesses;
    accesses.reserve(plan.order.size());
    for (const auto p : plan.order)
    {
        auto& passAccesses = accesses.emplace_back();
        std::map<std::pair<std::uint32_t, bool>, std::size_t> accessed; // Image or buffer -> its access in passAccesses
        for (const auto entry : accessesOf(declarations, p))
        {
            const auto target = planned[entry].target;
            const bool previous = planned[entry].previous;
            const auto declared = entries[entry].access;
            const auto leftAs = entries[entry].leftAs;
            if (declared.usage == Usage::HostWrite || declared.usage == Usage::HostRead) // No GPU access: nothing to merge
            {
                passAccesses.push_back({ target, declared, previous });
                continue;
            }

            const auto [found, inserted] = accessed.try_emplace(std::pair{ target, previous }, passAccesses.size());
            if (inserted)
            {
                passAccesses.push_back({ target, declared, previous, leftAs });
                continue;
            }
            auto& access = passAccesses[found->second];
            if (access.leftAs && leftAs && *access.leftAs != *leftAs)
            {
                return invalid(std::format("Pass '{}' leaves texture '{}' as both {} and {}",
                    passLabel(declarations, p), entries[target].name, usageName(*access.leftAs), usageName(*leftAs)));
            }
            if (const auto merged = mergedUsage(access.access, declared))
            {
                access.access = *merged;
                access.leftAs = access.leftAs ? access.leftAs : leftAs;
                continue;
            }
            return invalid(std::format("Pass '{}' accesses {} '{}' as both {} and {}, which one barrier can't prepare",
                passLabel(declarations, p), planned[target].kind == ResourceKind::Image ? "texture" : "buffer",
                entries[target].name, usageName(access.access), usageName(declared)));
        }
    }

    std::vector<PlannedResource> resources(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        resources[i].kind = planned[i].kind;
        if (const auto* texture = std::get_if<TextureDesc>(&entries[i].info))
            resources[i].lifetime = texture->lifetime;
        else if (const auto* importedTexture = std::get_if<ImportedTextureDesc>(&entries[i].info))
            resources[i] = { .kind = planned[i].kind, .imported = true, .before = importedTexture->before, .after = importedTexture->after };
        else if (const auto* importedBuffer = std::get_if<ImportedBufferDesc>(&entries[i].info))
            resources[i] = { .kind = planned[i].kind, .imported = true, .before = importedBuffer->before, .after = importedBuffer->after };
    }
    plan.transitions = planTransitions(accesses, resources);
    plan.endOfFrame = planEndOfFrame(accesses, resources);
    return plan;
}

auto accessesAfterFrame(const ResourceDeclarations& declarations, const GraphPlan& plan) -> std::vector<std::optional<Access>>
{
    const auto entries = declarations.entries();
    std::vector<std::optional<Access>> after(entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        if (const auto* texture = std::get_if<ImportedTextureDesc>(&entries[i].info))
            after[i] = texture->after;
        else if (const auto* buffer = std::get_if<ImportedBufferDesc>(&entries[i].info))
            after[i] = buffer->after;
    }
    for (const auto pass : plan.order)
    {
        const auto first = declarations.passFirstEntry(pass);
        const auto count = static_cast<std::uint32_t>(declarations.entriesOf(pass).size());
        for (auto i = first; i < first + count; ++i)
        {
            const auto& planned = plan.entries[i];
            const auto& entry = entries[i];
            const bool imported = std::holds_alternative<ImportedTextureDesc>(entries[planned.target].info) ||
                                  std::holds_alternative<ImportedBufferDesc>(entries[planned.target].info);
            const bool gpu = entry.access.usage != Usage::HostWrite && entry.access.usage != Usage::HostRead;
            if (!planned.previous && !imported && gpu)
                after[planned.target] = entry.leftAs.value_or(entry.access);
        }
    }
    for (std::size_t i = 0; i < entries.size(); ++i)
        after[i] = after[plan.entries[i].target];
    return after;
}

auto describePlan(const ResourceDeclarations& declarations, const GraphPlan& plan) -> std::string
{
    const auto entries = declarations.entries();
    const auto describeBarrier = [&](const Transition& transition) {
        std::string alsoAfter;
        for (const auto read : transition.alsoAfter)
            alsoAfter += std::format("{}{}", alsoAfter.empty() ? " (also after " : ", ", usageName(read));
        if (!alsoAfter.empty())
            alsoAfter += ")";
        return std::format("    barrier {}{}: {}{} -> {}{}\n", entries[transition.resource].name,
            transition.previous ? " (previous frame)" : "", transition.crossFrame ? "last frame's " : "",
            transition.from ? usageName(*transition.from) : "undefined", usageName(transition.to), alsoAfter);
    };

    std::string text;
    for (std::size_t i = 0; i < plan.order.size(); ++i)
    {
        const auto p = plan.order[i];
        text += std::format("{}. {}\n", i + 1, passLabel(declarations, p));
        for (const auto index : accessesOf(declarations, p))
        {
            const auto& entry = entries[index];
            const bool imports = std::holds_alternative<ImportedTextureDesc>(entry.info) || std::holds_alternative<ImportedBufferDesc>(entry.info);
            const bool references = std::holds_alternative<ResourceDeclarations::Reference>(entry.info);
            text += std::format("    {} {} {}{}{}\n", imports ? "import" : references ? "use   "
                                                                                      : "create",
                entries[plan.entries[index].target].name, // A reference by the name it resolved to
                usageName(entry.access), plan.entries[index].previous ? " (previous frame)" : "",
                entry.leftAs ? std::format(", left as {}", usageName(*entry.leftAs)) : std::string{});
        }
        for (const auto& transition : plan.transitions[i])
            text += describeBarrier(transition);
    }

    if (!plan.endOfFrame.empty())
    {
        text += "end of frame\n";
        for (const auto& transition : plan.endOfFrame)
            text += describeBarrier(transition);
    }

    text += "resources\n";
    for (std::uint32_t i = 0; i < entries.size(); ++i)
    {
        if (plan.entries[i].target != i)
            continue;
        const auto& entry = entries[i];
        if (const auto* texture = std::get_if<TextureDesc>(&entry.info))
        {
            text += std::format("    {}: texture {}{}{}\n", entry.name, rhi::formatName(texture->format),
                texture->arrayLayers > 1 ? std::format(", {} layers", texture->arrayLayers) : std::string{},
                texture->lifetime == Lifetime::Persistent ? ", persistent" : texture->lifetime == Lifetime::History ? ", history pair"
                                                                                                                    : "");
        }
        else if (const auto* imported = std::get_if<ImportedTextureDesc>(&entry.info))
        {
            text += std::format("    {}: imported texture {}\n", entry.name, rhi::formatName(imported->format));
        }
        else if (std::holds_alternative<ImportedBufferDesc>(entry.info))
        {
            text += std::format("    {}: imported buffer\n", entry.name);
        }
        else
        {
            text += std::format("    {}: buffer{}{}\n", entry.name, plan.entries[i].hostWritten ? ", host written" : "", plan.entries[i].hostRead ? ", host read" : "");
        }
    }
    return text;
}
}
