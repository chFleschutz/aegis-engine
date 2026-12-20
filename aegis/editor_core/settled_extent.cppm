export module aegis.editor.core:settled_extent;
import std;

export namespace aegis::editor
{
/// @brief A size in pixels.
struct PixelSize
{
    std::uint32_t width{ 0 };
    std::uint32_t height{ 0 };

    [[nodiscard]] auto operator==(const PixelSize&) const -> bool = default;
};

/// @brief The size a viewport renders at: it follows the panel's size once that has stayed the same for a few
///        frames, so dragging a panel's edge doesn't resize the frame graph every frame. The first size applies
///        at once, unless start gave one.
class SettledExtent
{
public:
    /// @brief Frames a new size has to stay before it applies.
    static constexpr std::uint32_t settleFrames{ 5 };

    /// @brief This frame's panel size, at least 1x1; returns the size to render at.
    auto update(PixelSize requested) -> PixelSize;

    /// @brief The size to render at, or none before the first update or after a reset.
    [[nodiscard]] auto current() const -> std::optional<PixelSize> { return m_current; }
    /// @brief Starts at 'size', the one expected before the panel has a size (the frame graph's first): current() is
    ///        'size', and a panel size other than it settles before it applies, as a later one does.
    void start(PixelSize size);
    /// @brief Forgets the size, as when the panel closes; the next update applies at once.
    void reset();

    /// @brief The size as the layout file keeps it: "Extent=<width>,<height>" of current(), else of saved(), else
    ///        "Extent=".
    [[nodiscard]] auto settingsLine() const -> std::string;
    /// @brief Reads a line settingsLine wrote into saved(); any other line, and a size with a 0, is ignored.
    void readSettingsLine(std::string_view line);
    /// @brief The size the layout file kept (readSettingsLine): the last run's, which the panel most likely has again;
    ///        none without one. It doesn't apply: the first update does.
    [[nodiscard]] auto saved() const -> std::optional<PixelSize> { return m_saved; }

private:
    std::optional<PixelSize> m_current;
    std::optional<PixelSize> m_saved;
    PixelSize m_pending;
    std::uint32_t m_stableFrames{ 0 };
};
}
