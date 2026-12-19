export module aegis.editor.core:graph_resources;
import std;

export namespace aegis::editor
{
/// @brief Bytes as the editor's memory figures show them: megabytes (1 MB = 2^20 bytes) with one decimal, "64.0 MB".
[[nodiscard]] auto formatMegabytes(std::uint64_t bytes) -> std::string;

/// @brief One resource the frame graph creates or imports, as the Renderer panel's resource table lists it. References
///        have no row, so each resource has one.
struct GraphResourceRow
{
    /// @brief The declaration creating or importing it: its index in ResourcePool::describe, a render_graph::ResourceId's.
    std::uint32_t resource{ 0 };
    /// @brief Its full name: "<scope>/<name>" for a scoped resource.
    std::string name;
    std::string kind;   ///< "Texture" or "Buffer"
    std::string format; ///< A texture's; empty for a buffer
    /// @brief A created texture's width and height as created now: its own, or its scope's or the output's times its
    ///        scale, or what a resize at run time gave it. None for a buffer or an imported texture.
    std::optional<std::array<std::uint32_t, 2>> extent;
    std::optional<std::uint32_t> mips;   ///< A created texture's, as created now
    std::optional<std::uint32_t> layers; ///< A created texture's, as created now
    /// @brief A texture's lifetime ("Frame", "Persistent", "History"), a buffer's copies ("Single", "Per frame"), or
    ///        "Imported".
    std::string lifetime;
    /// @brief The bytes it takes now (ResourcePool::memorySize). None for an imported resource: its owner holds the memory.
    std::optional<std::uint64_t> size;
};

/// @brief A column of the Renderer panel's resource table, in the table's order.
enum class GraphResourceColumn
{
    Name,
    Kind,
    Format,
    Extent,
    Mips,
    Layers,
    Lifetime,
    Size,
};

/// @brief Sorts 'rows' by 'column', the largest first with 'descending': text in byte order, an extent by its pixel count.
///        A row without the column's value sorts as the smallest; rows the column ties keep their names' order.
void sortGraphResources(std::span<GraphResourceRow> rows, GraphResourceColumn column, bool descending);

/// @brief The bytes of the rows that have a size: what the frame graph holds of them (ResourcePool::totalMemorySize
///        for every row).
[[nodiscard]] auto graphResourcesSize(std::span<const GraphResourceRow> rows) -> std::uint64_t;

/// @brief The passes of one scope, as the Renderer panel's pass list groups them.
struct PassGroup
{
    /// @brief The scope's name; empty for the unscoped passes (the shared and the output ones).
    std::string scope;
    /// @brief Indices into the scopes given to groupPassesByScope, in their order.
    std::vector<std::size_t> passes;
};

/// @brief Groups passes by scope. 'scopes' holds each pass's scope in execution order (empty: unscoped). A group per
///        scope, the unscoped passes in one too, in the order of each group's first pass; in a group, the passes keep
///        their order.
[[nodiscard]] auto groupPassesByScope(std::span<const std::string_view> scopes) -> std::vector<PassGroup>;
}
