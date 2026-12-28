export module aegis.particles:particle_emitter;

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.world;

export namespace aegis::particles
{
/// @brief Emits particles from its entity: sparks, smoke, dust. A Simulation holds the particles
///        themselves, and the world's ParticleSystem steps it.
/// @note Only the entity's location and rotation count, not its scale.
struct ParticleEmitter
{
    // Emission
    float rate{ 10.0f };               // Particles per second
    std::uint32_t burst{ 0 };          // Particles born at once when it starts: once, even if it loops
    bool loop{ true };                 // Emits until it is stopped
    float duration{ 1.0f };            // Seconds it emits when not looping
    bool playOnBegin{ true };          // Starts with the first update that sees it; otherwise it waits for play (see ParticleSystem)
    std::uint32_t maxParticles{ 256 }; // The budget: while this many live, no more are born

    // A particle's start. A variation is a fraction from 0 to 1: the value times a random factor from 1 - v to 1 + v
    float lifetime{ 1.0f }; // Seconds
    float lifetimeVariation{ 0.0f };
    float speed{ 1.0f }; // Meters per second
    float speedVariation{ 0.0f };
    float coneAngle{ math::radians(15.0f) }; // Radians, the half angle around the forward axis; pi: every direction
    float radius{ 0.0f };                    // Meters, of the sphere around the entity it is born in

    // Its motion
    math::Float3 acceleration{ 0.0f }; // Meters per second squared, in world space whatever 'worldSpace'
    float drag{ 0.0f };                // Per second: how fast its velocity fades

    // Its look, which goes from a start value at its birth to an end value at its death
    assets::AssetRef<assets::Texture> texture;
    SpriteBlend blend{ SpriteBlend::Alpha };
    math::Float4 startColor{ 1.0f }; // Linear, multiplies the texture; alpha is its opacity (0 to 1)
    math::Float4 endColor{ 1.0f, 1.0f, 1.0f, 0.0f };
    float intensity{ 1.0f }; // Multiplies the rgb: above 1 it can bloom
    float startSize{ 0.1f }; // Meters
    float endSize{ 0.1f };
    /// @brief Seconds. Above 0 the sprite's long side lies along the particle's velocity, its size plus speed times
    ///        this long, as a spark; 0: it faces the camera.
    float stretch{ 0.0f };
    std::uint32_t flipbookColumns{ 1 }; // The texture's grid of frames; a particle keeps one, picked at random
    std::uint32_t flipbookRows{ 1 };

    bool worldSpace{ true };       // Particles stay where they were born; false: they move with the emitter
    bool destroyWhenDone{ false }; // Destroys the entity once it emits no more and its last particle died
    std::uint32_t seed{ 0 };       // The same seed gives the same particles; 0: it is given one

    friend auto operator==(const ParticleEmitter&, const ParticleEmitter&) -> bool = default;
};

/// @brief Registers ParticleEmitter (see world::registerComponent), so a scene file saves it and the editor shows it.
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;
}
