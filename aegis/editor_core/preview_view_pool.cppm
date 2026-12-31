export module aegis.editor.core:preview_view_pool;
import std;

export namespace aegis::editor
{
/// @brief Which preview scene each preview view of the frame graph shows: the rules of the editor's PreviewViews, without
///        a GPU. A visible preview has a view of its own; the views are given out at the end of a frame (endFrame), when
///        it is known which previews were drawn. Only a view that joins or leaves needs a new frame graph, not one that
///        changes hands: so a preview without a view takes over a free one first, and a free view stays for a while.
class PreviewViewPool
{
public:
    /// @brief Names a preview for its lifetime; the caller picks them, each used once.
    using PreviewId = std::uint64_t;

    /// @brief The frames a view without a preview stays, before it leaves.
    static constexpr std::uint32_t idleFrames{ 120 };

    struct View
    {
        /// @brief "Preview", "Preview2", ...
        std::string name;
        /// @brief The preview it shows; none: a free view, which draws an empty world.
        std::optional<PreviewId> preview;
        /// @brief How many frames in a row it has been free.
        std::uint32_t idle{ 0 };
    };

    /// @brief 'preview' was drawn this frame, in a window that shows.
    void drawn(PreviewId preview);
    /// @brief 'preview' is gone, also when it was drawn this frame: its view is free.
    void remove(PreviewId preview);
    /// @brief Gives out the views for the previews drawn since the last call: one that wasn't drawn loses its view, and one
    ///        without a view takes the first free one, else a new one with the lowest free name. A view that was free for
    ///        idleFrames frames leaves.
    /// @param covered Full viewport hides every preview: none counts as drawn, and no view joins or leaves.
    void endFrame(bool covered);

    /// @brief The views, in the order they joined.
    [[nodiscard]] auto views() const -> std::span<const View> { return m_views; }
    /// @brief The view 'preview' has, as of the last endFrame; null without one.
    [[nodiscard]] auto viewOf(PreviewId preview) const -> const View*;

private:
    [[nodiscard]] auto freeName() const -> std::string;

    std::vector<View> m_views;
    std::vector<PreviewId> m_drawn; // Since the last endFrame, each once
};
}
