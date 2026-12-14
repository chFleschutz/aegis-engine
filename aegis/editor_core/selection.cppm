export module aegis.editor.core:selection;
import std;
import aegis.world;

namespace aegis::editor
{
/// @brief The next value of the clock the selections stamp their changes with (Selection::stamp,
///        ControlSelection::stamp), so which of them changed last can be told; never 0. Main thread only.
[[nodiscard]] auto nextSelectionStamp() -> std::uint64_t;
}

export namespace aegis::editor
{
/// @brief The selected entities, by StableId, and the active one (the last selected). An id stays valid when
///        its entity is destroyed and recreated with the same id, which an entity handle does not.
class Selection
{
public:
    /// @brief Selects only 'id', which becomes the active one.
    void select(StableId id);
    /// @brief Adds 'id' to the selection and makes it the active one.
    void add(StableId id);
    void remove(StableId id);
    /// @brief Removes 'id' if it is selected, else adds it as the active one (a Ctrl+click).
    void toggle(StableId id);
    /// @brief Selects only 'ids', in their order: the last becomes the active one.
    void assign(std::span<const StableId> ids);
    void clear();

    [[nodiscard]] auto contains(StableId id) const -> bool;
    [[nodiscard]] auto empty() const -> bool { return m_ids.empty(); }
    /// @brief The selected ids in the order they were selected; the active one is last.
    [[nodiscard]] auto ids() const -> std::span<const StableId> { return m_ids; }
    /// @brief The last selected id, or none.
    [[nodiscard]] auto active() const -> std::optional<StableId>;

    /// @brief Drops the ids whose entity no longer exists in 'registry'. Not a change stamp() counts: nobody selected.
    void prune(const world::Registry& registry);

    /// @brief When select, add, remove, toggle, assign or clear last changed the selection (even to what it was), on
    ///        the clock every selection shares: of two selections, the one with the larger stamp changed last. 0 if
    ///        none of them ran yet.
    [[nodiscard]] auto stamp() const -> std::uint64_t { return m_stamp; }

private:
    std::vector<StableId> m_ids;
    std::uint64_t m_stamp{ 0 };
};
}
