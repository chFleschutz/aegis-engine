// aegis.physics: rigid bodies through Jolt Physics. A PhysicsSystem per world simulates the entities with a Collider
// (and a RigidBody, or none for a static body) in fixed steps while the world plays. Jolt's headers are included only
// in this module's .cpp files.
//
// Partitions:
//   :components      RigidBody, Collider and its shapes, and registerComponents.
//   :layers          CollisionLayers, the project's named layers and the pairs that don't collide, and the LayerMask and
//                    LayerFilter that pick some of them.
//   :queries         Ray casts, sweeps and overlap tests against a playing world's bodies, and what a character touches.
//   :forces          Velocities, forces and impulses that scripts give a playing world's dynamic bodies.
//   :contacts        ContactBegin and ContactEnd, the events of bodies that touch, and one entity's contacts.
//   :physics_system  PhysicsSystem: the world's Jolt physics, its bodies and the poses written back.
export module aegis.physics;

export import :components;
export import :layers;
export import :queries;
export import :forces;
export import :contacts;
export import :physics_system;
