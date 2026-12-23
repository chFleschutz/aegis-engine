// aegis.particles: particle effects, simulated on the CPU. Pure code: it needs no device and no engine.
//
// Partitions:
//   :particle_emitter  The ParticleEmitter component and registerComponents.
//   :random            detail::Random, the simulation's random generator.
//   :simulation        Simulation: the particles of one emitter, stepped from its component and its pose.
export module aegis.particles;

export import :particle_emitter;
export import :random;
export import :simulation;
