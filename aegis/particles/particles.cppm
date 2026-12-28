// aegis.particles: particle effects, simulated on the CPU. Pure code: it needs no device and no engine.
//
// Partitions:
//   :particle_emitter  The ParticleEmitter component and registerComponents.
//   :particle_system   ParticleSystem, which steps a world's emitters, and for scripts play, stop, burst and isAlive.
//   :random            detail::Random, the simulation's random generator.
//   :simulation        Simulation: the particles of one emitter, stepped from its component and its pose.
export module aegis.particles;

export import :particle_emitter;
export import :particle_system;
export import :random;
export import :simulation;
