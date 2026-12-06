export module aegis.render_graph:schedule;
import std;
import :resource;

// The frame graph's pure logic, separate from any GPU object so it can be unit tested.

export namespace aegis::render_graph::detail
{
/// @brief A pass's declared resource entries (indices into the resource pool).
struct PassDecl
{
    std::vector<std::uint32_t> reads;
    std::vector<std::uint32_t> writes;
};

/// @brief A resource pool entry: either a resource it creates, or a reference (by name) to one.
struct EntryDecl
{
    std::optional<std::uint32_t> referenceTo; // The created entry this reference resolved to
};

/// @brief Orders passes by their resource accesses, following declaration order. A pass creating a
///        resource produces it first, wherever it is declared. After that, in declaration order, a
///        reader runs after the previous writer and before the next one, and a writer after the
///        previous writer. Passes without such a relation keep their add order.
/// @return Pass indices in execution order, or an error naming a dependency cycle.
[[nodiscard]] auto sortPasses(std::span<const PassDecl> passes, std::span<const EntryDecl> entries)
    -> std::expected<std::vector<std::uint32_t>, std::string>;

enum class ResourceKind
{
    Image,
    Buffer,
};

/// @brief What planning the barriers needs to know of a created or imported resource.
struct PlannedResource
{
    ResourceKind kind;
    Lifetime lifetime{ Lifetime::Frame }; // Of an image the graph creates
    bool imported{ false };
    std::optional<Access> before; // Imported: its last access when the frame starts
    std::optional<Access> after;  // Imported: the access it is left ready for
};

/// @brief One access of a resource by a pass, in the order the pass performs them.
struct PassAccess
{
    std::uint32_t resource; // A created entry (references already resolved)
    Access access;
    bool previous{ false }; // Of a history pair: the previous frame's image, not the current one
    /// @brief Of a texture: the access the pass leaves it in when that differs from 'access', after barriers of its
    ///        own inside its recording. The next barrier starts from it; the pass's own barrier still goes to 'access'.
    std::optional<Access> leftAs;
};

/// @brief A barrier a pass records before executing. 'from' is nullopt when the image's previous contents are
///        discarded.
struct Transition
{
    std::uint32_t resource;
    std::optional<Access> from;
    Access to;
    /// @brief The barrier is for the previous frame's image of a history pair.
    bool previous{ false };
    /// @brief 'from' is an access of the previous frame. A fresh image has none: the graph then transitions it
    ///        from undefined instead.
    bool crossFrame{ false };
    /// @brief Other reads the barrier also waits for: reads since the last barrier, in other states than 'from',
    ///        that needed no barrier of their own. Usually empty.
    std::vector<Access> alsoAfter;

    auto operator==(const Transition&) const -> bool = default;
};

/// @brief Plans the barriers of one frame. 'passes' holds each pass's accesses, in execution order.
///
/// - A Lifetime::Frame image's first access each frame transitions from undefined.
/// - A buffer's first access synchronizes with its last access of the previous frame, which may
///   still run on the GPU (same queue, so a barrier suffices). So does a persistent texture's.
/// - The images of a history pair swap, so each was the other a frame ago: the first access of the previous
///   frame's image synchronizes with the last access of the current one, and the first access of the current
///   image with the last access of the previous frame's (from undefined when no pass reads that).
/// - An imported resource's first access follows its 'before' access.
/// - Later accesses get a barrier when they write, or when they read in a state no barrier since the last write
///   made the data visible to: a barrier makes earlier writes visible to the access it names alone, so a read by
///   another stage or of another kind gets one of its own, the first time. A barrier that changes the layout writes
///   the image, so it counts as a write for the reads after it. A barrier comes from the previous access and also
///   waits for the reads since the last barrier that skipped theirs ('alsoAfter').
///   A pass accesses each image (or buffer) once: its barriers are all recorded together, before it runs.
/// - A texture a pass leaves in another access ('leftAs') is, after the pass, as if a barrier had moved it there: the
///   next barrier, the next frame's first and the end-of-frame barrier start from 'leftAs', and the data is visible to
///   it alone.
/// - The first access of a buffer, or of an imported resource with a 'before' access, follows the same rule: a buffer
///   from the state the same frame plan leaves it in, an imported resource from 'before'. Persistent textures and
///   history pairs always get a barrier on their first access, since their image may be fresh.
/// - HostWrite is no GPU access: the queue submission makes host writes visible.
/// - HostRead is no GPU access either: its barrier, from the buffer's last GPU access in the frame, is recorded at
///   the end of the frame (planEndOfFrame), after every pass, since the pass reading the buffer may write it too.
///   The CPU reads it before the next submission of its frame slot, so it orders nothing for the next frame: the
///   buffer's first access synchronizes with its last GPU access.
[[nodiscard]] auto planTransitions(std::span<const std::vector<PassAccess>> passes,
    std::span<const PlannedResource> resources) -> std::vector<std::vector<Transition>>;

/// @brief The barriers recorded after the last pass: each buffer declared with access::hostRead is made visible to
///        the host after its last GPU access, and each imported resource the frame accessed is left ready for its
///        'after' access. Like the frame's barriers, they also wait for the reads since the last barrier
///        ('alsoAfter'); an imported resource also gets one, from and to the same state, when such reads are left.
[[nodiscard]] auto planEndOfFrame(std::span<const std::vector<PassAccess>> passes,
    std::span<const PlannedResource> resources) -> std::vector<Transition>;
}
