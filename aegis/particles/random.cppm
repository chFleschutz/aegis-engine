export module aegis.particles:random;

import std;

export namespace aegis::particles::detail
{
/// @brief A 32-bit PCG (PCG-XSH-RR 64/32): the same seed gives the same numbers on every standard library, which
///        std's distributions do not
class Random
{
public:
    explicit constexpr Random(std::uint64_t seed) noexcept
    {
        next();
        m_state += seed;
        next();
    }

    constexpr auto next() noexcept -> std::uint32_t
    {
        const std::uint64_t old = m_state;
        m_state = old * 6364136223846793005u + s_increment;
        const auto shifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
        return std::rotr(shifted, static_cast<int>(old >> 59u));
    }

    /// @brief Uniform in [0, 1), from the top 24 bits, which a float holds exactly
    constexpr auto unit() noexcept -> float { return static_cast<float>(next() >> 8u) * 0x1p-24f; }

    /// @brief Uniform in [-1, 1)
    constexpr auto signedUnit() noexcept -> float { return unit() * 2.0f - 1.0f; }

    /// @brief Uniform in [0, count), 0 for a count of 0
    constexpr auto below(std::uint32_t count) noexcept -> std::uint32_t
    {
        return static_cast<std::uint32_t>((static_cast<std::uint64_t>(next()) * count) >> 32u);
    }

private:
    static constexpr std::uint64_t s_increment{ (54u << 1u) | 1u }; // The stream of PCG's reference output

    std::uint64_t m_state{ 0 };
};
}
