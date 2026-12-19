export module aegis.render_graph:declarations;
import std;
import :error;
import :resource;
import :schedule;
import aegis.rhi;

export namespace aegis::render_graph
{
/// @brief One resource declaration as tools show it (the editor's renderer panel).
struct ResourceDescription
{
    enum class Kind
    {
        Texture,
        Buffer,
        Reference,
    };

    std::string_view name;
    Kind kind;
    Access access;
    std::optional<rhi::Format> format; // Textures only
    /// @brief Of a texture the declaration creates: as declared (format, extent or output scale, mips, layers,
    ///        lifetime). Its size now, after a resize, is ResourcePool::extent's.
    std::optional<TextureDesc> texture;
    /// @brief Of a buffer the declaration creates: as declared (size, per frame). Its size now is ResourcePool::bufferSize's.
    std::optional<BufferDesc> buffer;
    /// @brief The declaration imports the resource: its owner holds the memory, not the graph.
    bool imported{ false };
};

/// @brief The name a resource 'name' created in the scope 'scope' has in the graph: "<scope>/<name>", its full name.
///        Any pass reaches the resource by it (ResourceDeclarations::addReference), inside another scope too.
[[nodiscard]] auto scopedName(std::string_view scope, std::string_view name) -> std::string;

/// @brief What the passes declare: the resources they create and every access they make, each stated once,
///        in the order the passes declared them. Needs no device, so a graph can be declared and planned
///        without one. Passes declare in their constructor; the declarations stay unchanged once compiled.
///
/// A pass's reads and writes follow from its declarations: an access is a write when its kind writes
/// (detail::isWrite) or when it creates the resource.
///
/// Passes declared inside a scope (beginScope) form a subgraph of their own, such as one view's scene passes: the
/// resources they create are named "<scope>/<name>" (scopedName), and their references find a resource of their
/// scope first, then one created outside any scope. So the same passes can be added once per scope, each scope
/// with its own resources, and still share the unscoped ones. A reference by full name ("<scope>/<name>") reaches
/// any scope's resource, such as a view's lighting reading a shadow view's depth.
class ResourceDeclarations
{
public:
    /// @brief A scope: passes whose resources are named after it, and the extent its textures follow.
    struct Scope
    {
        std::string name;
        /// @brief The extent the scope's textures without one of their own follow (TextureDesc::extent); none: the
        ///        output's, like unscoped textures. FrameGraph::resized(scope, extent) changes it.
        std::optional<rhi::Extent2D> extent;
    };

    /// @brief An access to a resource another pass creates or imports, found by name at compile time.
    struct Reference
    {
        bool previous{ false }; // To the previous frame's image of a history pair
    };

    using Info = std::variant<TextureDesc, BufferDesc, Reference, ImportedTextureDesc, ImportedBufferDesc>;

    struct Entry
    {
        std::string name;
        Access access;
        Info info;
        /// @brief Of a texture: the access the pass leaves it in, when the pass moves it on from 'access' with barriers of
        ///        its own. None: the pass leaves it as declared.
        std::optional<Access> leftAs;
        std::uint32_t pass; // The pass that made the declaration
        /// @brief The scope the pass was declared in. A created resource's name already includes it; a reference
        ///        keeps the name it was declared with and is resolved in this scope first.
        std::optional<std::uint32_t> scope;
    };

    /// @brief Starts the next pass: the declarations that follow belong to it. GraphBuilder::add calls this
    ///        before it constructs a pass.
    /// @return The pass's index, in the order the passes were added.
    auto beginPass(std::string_view name = {}) -> std::uint32_t;
    /// @brief Names the pass; inside a scope, "<scope>/<name>".
    auto setPassName(std::uint32_t pass, std::string_view name) -> void;

    /// @brief Starts the scope 'name': the passes that follow, until endScope, belong to it. Scopes don't nest, and
    ///        each name is used once: not empty, without a '/'.
    /// @return The scope's index, in the order the scopes were begun.
    auto beginScope(std::string_view name, std::optional<rhi::Extent2D> extent = std::nullopt) -> std::uint32_t;
    /// @brief Ends the current scope: the passes that follow belong to none.
    auto endScope() -> void;
    [[nodiscard]] auto scopes() const noexcept -> std::span<const Scope> { return m_scopes; }
    /// @brief The index of the scope 'name', or none.
    [[nodiscard]] auto findScope(std::string_view name) const -> std::optional<std::uint32_t>;

    /// @brief Declares a texture the current pass creates. Names are unique among created resources (a scoped
    ///        resource's is its scoped name).
    /// @param leftAs The access the pass leaves the texture in, when its own barriers move it on from 'access' (one that
    ///        walks the mips, say): the next barrier starts from it. Its barriers before the pass still go to 'access'.
    auto addTexture(std::string_view name, Access access, const TextureDesc& desc, std::optional<Access> leftAs = std::nullopt)
        -> ResourceId;
    /// @brief Declares a buffer the current pass creates. Names are unique among created resources.
    auto addBuffer(std::string_view name, Access access, const BufferDesc& desc) -> ResourceId;
    /// @brief Declares a texture owned outside the graph, which the current pass accesses. The owner binds the
    ///        image with FrameGraph::bind; other passes reach it with addReference.
    auto importTexture(std::string_view name, Access access, const ImportedTextureDesc& desc) -> ResourceId;
    /// @brief Declares a buffer owned outside the graph, which the current pass accesses. The owner binds the
    ///        buffer with FrameGraph::bind; other passes reach it with addReference.
    auto importBuffer(std::string_view name, Access access, const ImportedBufferDesc& desc) -> ResourceId;
    /// @brief Declares an access of the current pass to a resource another pass creates or imports, found by
    ///        name at compile time. A name with a '/' is a full name (scopedName) and finds that resource as
    ///        written, from any scope or none (so a scoped resource whose own name has a '/' is reached only by
    ///        its full name). Any other name, inside a scope, finds the scope's resource of that name if there
    ///        is one, else the unscoped one.
    /// @param leftAs For a texture, as addTexture's.
    auto addReference(std::string_view name, Access access, std::optional<Access> leftAs = std::nullopt) -> ResourceId;
    /// @brief Declares a read of the previous frame's image of the history pair 'name' (a texture created with
    ///        Lifetime::History). The returned id is that image in the ResourcePool, a different one each
    ///        frame. It orders the pass against no other: the pass creating the pair may read it too.
    auto addHistoryReference(std::string_view name, Access access) -> ResourceId;

    [[nodiscard]] auto entries() const noexcept -> std::span<const Entry> { return m_entries; }
    [[nodiscard]] auto passCount() const noexcept -> std::uint32_t { return static_cast<std::uint32_t>(m_passNames.size()); }
    [[nodiscard]] auto passName(std::uint32_t pass) const -> std::string_view { return m_passNames[pass]; }
    /// @brief The scope the pass 'pass' was declared in, or none.
    [[nodiscard]] auto passScope(std::uint32_t pass) const -> std::optional<std::uint32_t> { return m_passScopes[pass]; }

    /// @brief The declarations the pass 'pass' made, in declaration order: one range of entries(), since a pass
    ///        declares everything between its beginPass and the next. Its first entry's index is passFirstEntry.
    [[nodiscard]] auto entriesOf(std::uint32_t pass) const -> std::span<const Entry>;
    /// @brief The index in entries() of the pass's first declaration (where entriesOf begins).
    [[nodiscard]] auto passFirstEntry(std::uint32_t pass) const -> std::uint32_t { return m_passFirstEntries[pass]; }
    /// @brief What the pass reads: its declarations that do not write, in declaration order. For tools; the graph
    ///        walks entriesOf.
    [[nodiscard]] auto reads(std::uint32_t pass) const -> std::vector<ResourceId>;
    /// @brief What the pass writes (or creates), in declaration order. For tools, like reads.
    [[nodiscard]] auto writes(std::uint32_t pass) const -> std::vector<ResourceId>;

    /// @brief Every declaration, in the order passes made them.
    [[nodiscard]] auto describe() const -> std::vector<ResourceDescription>;
    [[nodiscard]] auto name(ResourceId handle) const -> std::string_view { return m_entries[handle.index].name; }
    /// @brief The declaration creating or importing the resource 'name' (not a reference to it), or none. A scoped
    ///        resource goes by its scoped name (scopedName).
    [[nodiscard]] auto find(std::string_view name) const -> std::optional<ResourceId>;

private:
    auto add(std::string_view name, Access access, Info info, std::optional<Access> leftAs = std::nullopt) -> ResourceId;

    std::vector<Entry> m_entries;
    std::vector<std::string> m_passNames;
    std::vector<std::optional<std::uint32_t>> m_passScopes; // Per pass
    std::vector<std::uint32_t> m_passFirstEntries;          // Per pass: the index of its first entry
    std::vector<Scope> m_scopes;
    std::optional<std::uint32_t> m_scope; // The current scope
};

/// @brief What the plan knows of one entry of the declarations. The usage and host fields are set on the entry
///        that creates the resource and gather every access to it.
struct PlannedEntry
{
    /// @brief The entry that creates the resource (itself for a creator).
    std::uint32_t target{ 0 };
    detail::ResourceKind kind{ detail::ResourceKind::Image };
    /// @brief Of a created texture: what every access to it needs, plus TextureDesc::usage.
    rhi::ImageUsage imageUsage{ rhi::ImageUsage::None };
    /// @brief Of a created buffer: what every access to it needs.
    rhi::BufferUsage bufferUsage{ rhi::BufferUsage::None };
    /// @brief Of a created buffer: some pass writes it from the CPU.
    bool hostWritten{ false };
    /// @brief Of a created buffer: some pass reads it from the CPU (access::hostRead).
    bool hostRead{ false };
    /// @brief The access is to the previous frame's image of a history pair.
    bool previous{ false };
};

/// @brief The outcome of compiling declarations, in terms of entries (indices into the declarations).
struct GraphPlan
{
    /// @brief Per entry of the declarations, in their order.
    std::vector<PlannedEntry> entries;
    /// @brief Pass indices in execution order.
    std::vector<std::uint32_t> order;
    /// @brief Per entry of 'order': the barriers recorded before the pass.
    std::vector<std::vector<detail::Transition>> transitions;
    /// @brief The barriers recorded after the last pass, which leave imported resources as declared.
    std::vector<detail::Transition> endOfFrame;
};
}

export namespace aegis::render_graph::detail
{
/// @brief Compiles declarations into a plan without touching a device: resolves references, checks them, orders
///        the passes, merges the usage flags each resource needs and plans the barriers between passes.
/// @return InvalidGraph, naming the passes and resources involved, when
///         - two resources have the same name,
///         - a reference names nothing (in its scope or outside any),
///         - a history reference names a texture that is no history pair, or writes,
///         - an access is of a kind its resource does not support (a buffer usage on a texture or the reverse),
///         - a buffer is declared with a 'leftAs' access, or a texture with one that is no texture usage,
///         - an access names a layer (Access::layer) of a resource that is not a texture the graph creates, or a
///           'leftAs' access or an imported texture's 'before' or 'after' names one,
///         - an access::hostRead declaration names a buffer that is not a per-frame one the graph creates, a buffer
///           is declared with both HostRead and HostWrite, or a GPU access of a buffer is declared after its
///           HostRead,
///         - one pass accesses a resource twice, in two accesses one barrier can't prepare (its barriers are all
///           recorded before it runs; two accesses of one kind merge, joining their stages, two attachment writes of
///           other layers merge into one of the whole image, and a storage read and write merge into the write; their
///           'leftAs', if both have one, must be the same), or
///         - the passes depend on each other in a cycle.
[[nodiscard]] auto compilePlan(const ResourceDeclarations& declarations) -> std::expected<GraphPlan, Error>;

/// @brief The access each resource is in between frames, once a frame has run, per entry of the declarations (a reference
///        gets its resource's): of a resource the graph creates, its last GPU access in execution order, or the 'leftAs'
///        that access declared; of an imported one, its 'after' access. None for a resource no pass accesses on the GPU
///        and an imported buffer without an 'after'. Of a history pair, the current image's: the one this frame wrote,
///        which the next frame reads as the previous one. For reading a resource back between frames (Engine::readTexture).
[[nodiscard]] auto accessesAfterFrame(const ResourceDeclarations& declarations, const GraphPlan& plan)
    -> std::vector<std::optional<Access>>;

/// @brief The plan as text: the passes in execution order with their accesses and barriers, then the created
///        resources. Accesses and barriers that reach into the previous frame are marked. For snapshot tests,
///        so a change to scheduling or synchronization shows up as a diff.
[[nodiscard]] auto describePlan(const ResourceDeclarations& declarations, const GraphPlan& plan) -> std::string;
}
