export module aegis.physics:layers;

import std;

export namespace aegis::physics
{
/// @brief A set of collision layers by index (bit i is the layer i), which a physics query's hits must be on
struct LayerMask
{
    std::uint16_t bits{ 0 };

    /// @brief Every layer
    [[nodiscard]] static constexpr auto all() -> LayerMask { return LayerMask{ .bits = 0xffff }; }
    /// @brief The layer 'index' alone; none for an index from 16 up
    [[nodiscard]] static constexpr auto of(std::uint32_t index) -> LayerMask
    {
        return index < 16 ? LayerMask{ .bits = static_cast<std::uint16_t>(1u << index) } : LayerMask{};
    }

    [[nodiscard]] constexpr auto contains(std::uint32_t index) const -> bool { return index < 16 && (bits & (1u << index)) != 0; }

    [[nodiscard]] friend constexpr auto operator|(LayerMask a, LayerMask b) -> LayerMask
    {
        return LayerMask{ .bits = static_cast<std::uint16_t>(a.bits | b.bits) };
    }
    [[nodiscard]] friend constexpr auto operator&(LayerMask a, LayerMask b) -> LayerMask
    {
        return LayerMask{ .bits = static_cast<std::uint16_t>(a.bits & b.bits) };
    }
    [[nodiscard]] friend constexpr auto operator~(LayerMask mask) -> LayerMask { return LayerMask{ .bits = static_cast<std::uint16_t>(~mask.bits) }; }
    [[nodiscard]] constexpr auto operator==(const LayerMask&) const -> bool = default;
};

/// @brief A project's collision layers: up to 16 names, index 0 being Default, and the pairs of layers whose bodies
///        don't collide. Every other pair collides, a layer with itself too. The project file's "physics" section fills
///        it; the default value has Default alone, so every body collides with every other.
class CollisionLayers
{
public:
    static constexpr std::uint32_t MAX_LAYERS{ 16 };
    static constexpr std::string_view DEFAULT_NAME{ "Default" };

    CollisionLayers();

    /// @brief Adds a layer at the next index; false for an empty name, a name taken, or when it has MAX_LAYERS
    auto add(std::string_view name) -> bool;
    /// @brief Makes the bodies on the layers 'a' and 'b' (the same one, for a layer that ignores itself) pass through
    ///        each other; false for an unknown name
    auto ignore(std::string_view a, std::string_view b) -> bool;

    /// @brief The number of layers, Default included
    [[nodiscard]] auto count() const -> std::uint32_t { return static_cast<std::uint32_t>(m_names.size()); }
    /// @brief The layers' names by index; the first is DEFAULT_NAME
    [[nodiscard]] auto names() const -> std::span<const std::string> { return m_names; }
    /// @brief The index of the layer 'name'; 0 (Default) for an empty name, none for an unknown one
    [[nodiscard]] auto index(std::string_view name) const -> std::optional<std::uint32_t>;
    /// @brief Whether the bodies on the layers 'a' and 'b' collide; false for an index from count() up
    [[nodiscard]] auto collides(std::uint32_t a, std::uint32_t b) const -> bool;
    /// @brief The mask of the named layers; none when a name is unknown
    [[nodiscard]] auto mask(std::initializer_list<std::string_view> names) const -> std::optional<LayerMask>;

    [[nodiscard]] auto operator==(const CollisionLayers&) const -> bool = default;

private:
    std::vector<std::string> m_names;
    std::array<LayerMask, MAX_LAYERS> m_collides; // Row i: the layers that layer i collides with
};
}
