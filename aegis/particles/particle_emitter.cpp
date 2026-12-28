module aegis.particles;

import std;
import aegis.math;
import aegis.reflect;
import aegis.world;

namespace aegis::particles
{
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    using reflect::FieldWidget;

    auto builder = world::registerComponent<ParticleEmitter>(types, "ParticleEmitter");
    if (!builder)
        return std::unexpected{ builder.error() };
    builder->displayName("Particle Emitter")
        .category("Rendering")
        .field("rate", &ParticleEmitter::rate, { .min = 0.0, .step = 1.0, .tooltip = "Particles per second", .group = "Emission" })
        .field("burst", &ParticleEmitter::burst, { .step = 1.0, .tooltip = "Particles born at once when it starts", .group = "Emission" })
        .field("loop", &ParticleEmitter::loop, { .tooltip = "Emits until it is stopped; otherwise for the duration", .group = "Emission" })
        .field("duration", &ParticleEmitter::duration, { .min = 0.0, .step = 0.1, .unit = "s", .tooltip = "How long it emits when not looping", .group = "Emission" })
        .field("playOnBegin", &ParticleEmitter::playOnBegin, { .tooltip = "Starts when the world begins playing, or when it is added to a playing world", .group = "Emission" })
        .field("maxParticles", &ParticleEmitter::maxParticles, { .step = 1.0, .tooltip = "While this many live, no more are born", .group = "Emission" })
        .field("lifetime", &ParticleEmitter::lifetime, { .min = 0.0, .step = 0.1, .unit = "s", .group = "Start" })
        .field("lifetimeVariation", &ParticleEmitter::lifetimeVariation, { .widget = FieldWidget::Slider, .min = 0.0, .max = 1.0, .tooltip = "Each particle's lifetime is up to this fraction shorter or longer", .group = "Start" })
        .field("speed", &ParticleEmitter::speed, { .step = 0.1, .unit = "m/s", .group = "Start" })
        .field("speedVariation", &ParticleEmitter::speedVariation, { .widget = FieldWidget::Slider, .min = 0.0, .max = 1.0, .tooltip = "Each particle's speed is up to this fraction slower or faster", .group = "Start" })
        .field("coneAngle", &ParticleEmitter::coneAngle, { .widget = FieldWidget::Angle, .min = 0.0, .max = math::radians(180.0), .tooltip = "Half angle around the entity's forward axis the particles leave in (180: every direction)", .group = "Start" })
        .field("radius", &ParticleEmitter::radius, { .min = 0.0, .step = 0.01, .unit = "m", .tooltip = "Of the sphere the particles are born in", .group = "Start" })
        .field("acceleration", &ParticleEmitter::acceleration, { .step = 0.1, .unit = "m/s²", .tooltip = "In world space: gravity, wind", .group = "Motion" })
        .field("drag", &ParticleEmitter::drag, { .min = 0.0, .step = 0.1, .tooltip = "Per second: how fast a particle's velocity fades", .group = "Motion" })
        .field("worldSpace", &ParticleEmitter::worldSpace, { .tooltip = "Particles stay where they were born; otherwise they move with the emitter", .group = "Motion" })
        .field("texture", &ParticleEmitter::texture, { .group = "Look" })
        .field("blend", &ParticleEmitter::blend, { .tooltip = "Alpha: covers by its alpha. Additive: adds its color, a glow. Premultiplied: its color already holds its alpha", .group = "Look" })
        .field("startColor", &ParticleEmitter::startColor, { .widget = FieldWidget::Color, .tooltip = "At a particle's birth; multiplies the texture", .group = "Look" })
        .field("endColor", &ParticleEmitter::endColor, { .widget = FieldWidget::Color, .tooltip = "At a particle's death; multiplies the texture", .group = "Look" })
        .field("intensity", &ParticleEmitter::intensity, { .min = 0.0, .step = 0.1, .tooltip = "Multiplies the color: above 1 it can bloom", .group = "Look" })
        .field("startSize", &ParticleEmitter::startSize, { .min = 0.0, .step = 0.01, .unit = "m", .tooltip = "At a particle's birth", .group = "Look" })
        .field("endSize", &ParticleEmitter::endSize, { .min = 0.0, .step = 0.01, .unit = "m", .tooltip = "At a particle's death", .group = "Look" })
        .field("stretch", &ParticleEmitter::stretch, { .min = 0.0, .step = 0.01, .unit = "s", .tooltip = "Lengthens a particle along its velocity by its speed times this, as a spark (0: it faces the camera)", .group = "Look" })
        .field("flipbookColumns", &ParticleEmitter::flipbookColumns, { .min = 1.0, .step = 1.0, .tooltip = "Frames across the texture; each particle shows one, picked at random", .group = "Look" })
        .field("flipbookRows", &ParticleEmitter::flipbookRows, { .min = 1.0, .step = 1.0, .tooltip = "Frames down the texture", .group = "Look" })
        .field("destroyWhenDone", &ParticleEmitter::destroyWhenDone, { .tooltip = "Destroys the entity once it emits no more and its last particle died" })
        .field("seed", &ParticleEmitter::seed, { .step = 1.0, .tooltip = "The same seed gives the same particles (0: it is given one)", .advanced = true });
    return builder->status();
}
}
