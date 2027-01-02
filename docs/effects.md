# Effects: how a game shows a shot

Which component draws which effect, what each one can't do, and how the samples' weapon uses them
together. The comments in `aegis/world/render_components.cppm` and
`aegis/particles/particle_emitter.cppm` are the reference; the terms (**sprite**, **billboard**,
**decal**, **view model**, **particle emitter**) are defined in [`GLOSSARY.md`](../GLOSSARY.md). The
worked example is `scenes/firing_range.scene` of the samples, with the scripts
`games/examples/weapon.cpp` and `expire.cpp`; how to run it is in
[`games/README.md`](../games/README.md).

`import aegis.game;` brings in the components, `physics::raycast` and `particles::burst`. The
components are registered, so a scene file or a prefab holds them and the editor's Inspector edits them.

## Which one draws it

| The effect | Use | In the sample |
|---|---|---|
| one flat picture in the air: a flash, a beam, a marker | a `Billboard` | the muzzle flash, the tracer |
| many short-lived points: sparks, smoke, dust | a `ParticleEmitter` | the impact's sparks and smoke |
| a mark on a surface: a bullet hole, a stain | a `Decal` | the bullet hole |
| what the player holds | a `ViewModel` on its top entity | the weapon |
| a surface that glows | a material's `emissiveStrength` | the glowing target |
| one object that flashes or is marked | a `Tint` on its top entity | |
| a surface one sees through | a material's `alphaMode` | the shield |

None of them lights the scene: a flash that brightens the wall needs a `PointLight` beside it, which
the sample leaves out.

## Billboards

A `Billboard` draws one textured quad at its entity, unlit and turned to the camera. Its `size` is in
meters, times the entity's scale. `facing` decides how it turns:

- **`Camera`:** it lies in the view's plane, upright on screen. The muzzle flash.
- **`Axis`:** its height runs along the entity's forward axis, and it turns about that axis towards
  the camera. The tracer: its prefab is 1 m long, and `Weapon` spawns it halfway between the muzzle
  and the hit, facing along the shot and scaled along its forward axis to the length. Seen end on, it
  has no width.

`blend` is how it covers what is behind it: `Alpha` for something solid, `Additive` for light,
`Premultiplied` for a texture that holds both. `intensity` above 1 makes it brighter than white, so
that it blooms.

Its limits:

- Sprites (billboards and particles) are drawn after every blended mesh, so one behind a pane of
  glass shows in front of it.
- Where one cuts through a wall it ends in a hard edge.
- The texture's border must be transparent, or the quad's edge shows.

To hide one for a moment, call `setHidden(true)` on its entity, as `Weapon` does between shots. It hides the
entity with everything below it, so a `PointLight` under the flash goes dark with it ([`scripting.md`](scripting.md),
part 4).

## Particle emitters

A `ParticleEmitter` sends out particles along its entity's forward axis, in a cone. It is used in one
of two ways:

- **It runs on:** a torch, a chimney. `loop` stays on and `rate` says how many per second.
- **Once per event:** `loop` off, `rate` 0, and `burst` is the number born at once. The impact's sparks
  and smoke do this. The emitter starts with the first update that sees it, so spawning the prefab is
  all it takes. One that stays in the scene fires again with `particles::play` or `particles::burst`.

`stretch` draws a particle long along its velocity (the sparks). `flipbookColumns` and `flipbookRows`
cut the texture into pictures, of which each particle keeps one (the smoke's four puffs). Color,
opacity and size go from a start to an end value over a particle's life. With `seed` 0 each emitter
gets a seed of its own, so two impacts don't look alike.

Its limits:

- `maxParticles` is a budget: while that many live, no more are born, and a burst above it is cut off.
- Particles collide with nothing, take no light and cast no shadow.
- The CPU steps every one of them, so keep the budget to what the effect needs.
- The entity's scale doesn't count: size them with `startSize` and `endSize`.

`particles::isAlive` says whether an emitter still emits or has particles left. `destroyWhenDone`
destroys its entity when it hasn't; the sample's sparks go with their impact instead.

## Decals

A `Decal` projects a material onto the opaque surfaces in its box, along its entity's forward axis. The
box is 1 m on each side times the entity's scale. At a hit it faces **into** the surface, against the
hit's normal.

- **Keep the box shallow.** Everything opaque inside it is painted, so a deep box also marks the wall
  behind a thin target. The bullet hole's is 0.3 m wide and 0.1 m deep.
- **It takes a PBR material** and blends the material's color, normal, roughness, metallic and ambient
  occlusion over the surface's, by the material's alpha. It never glows, and it shows nothing on an
  unlit surface or on a blended one, such as the shield.
- **The texture's border must be transparent:** the material's sampler repeats the image, so what is on
  one edge of the box also shows on the opposite one.
- **A normal map's sidecar needs `"srgb": false`,** which a new texture's doesn't have.
- **`order` decides which one covers which.** `Weapon` gives each hole the number of its shot, so a
  newer one lies on top.
- **`angleFade`** fades it out on surfaces that turn away from it, such as the target's edge.

**On something that moves** a decal is a child of it and moves with it: `Weapon` gives
`Script::spawn` the entity it hit as the parent. It does so for an entity with a `DynamicTag`,
which the physics system gives every body that moves. Any other mark stays in the world, also when a
script moves the entity of a static body: give such an entity a kinematic `RigidBody`.

A child's `Transform` is in its parent's space, so the hit's pose is turned into the target's first
(`world::toLocal`). Use the target's `world::globalFromTransforms` for that: in a script's update its
`GlobalTransform` is still last frame's. Give the moving entity a scale of 1 and put its scaled mesh on
a child, or the scale stretches every mark on it.

**Nothing removes a decal by itself.** The impact's root has the sample's `Expire` script, which fades
the mark out and destroys the impact, holder included, 8 s after the shot. Without it every shot would
leave its entities behind.

## View models

A `ViewModel` on the weapon's top entity marks it and everything below it as held. The main camera draws
them with a field of view of their own (`fov`) and at `depthScale` times their distance, so the weapon
stays whole when the player stands against a wall that it reaches into.

- **The weapon is a child of the camera** and moves with it.
- **Only the picture changes.** Transforms, physics and scripts see the weapon where it is. What starts at
  the muzzle, as the tracer does, asks for the place it is drawn at:
  `viewModelTransform(registry, muzzle)`.
- **Shoot from the camera, not from the muzzle:** the ray then goes to the middle of the screen, and it
  can't start inside a wall the weapon reaches into.
- **`Camera::near` still clips it.** Keep it below `depthScale` times the distance of the nearest part;
  the sample's camera has 0.03 m.
- **It counts for meshes, skinned meshes and billboards.** A particle emitter below it emits from where
  its entity is, not from where the weapon is drawn.
- **It works in play only.** The editor's viewport shows the weapon at its authored place.

## Materials that glow

A PBR material's `emissive` is a color from 0 to 1, and `emissiveStrength` multiplies it. Far enough
above 1, the surface is brighter than white and blooms:

```json
"parameters": { "emissive": [1, 0.07, 0.01], "emissiveStrength": 6 }
```

How much it blooms is up to the main camera's `PostProcess`: `bloomThreshold` is the brightness bloom
starts at. The sample sets it to 2, so that the lit walls don't bloom. The tone mapping turns a
bright color towards white, so choose a more saturated `emissive` than the one you want to see: the
target's is nearly pure red and shows orange.

Materials are shared: changing a parameter changes every object with that material. To change the look of one
object, give it a `Tint`.

## An object that flashes

A `Tint` on an object's top entity changes the look of its meshes and of all below it, whatever materials they
have: `color` multiplies the surface's color, and `emissive` is added to the light it gives off. A flash is an
`emissive` that fades out:

```cpp
class HitFlash : public aegis::Script
{
public:
    AEGIS_FIELD(color) aegis::math::Float3 color{ 1.0f, 0.2f, 0.1f };
    AEGIS_FIELD(strength, .min = 0.0) float strength{ 4.0f };
    AEGIS_FIELD(duration, .min = 0.01, .unit = "s") float duration{ 0.15f };
    AEGIS_FIELD(left, .unit = "s", .state = true) float left{ 0.0f };

    // Called by the script that hits it
    void flash() { left = duration; }

    void onUpdate(float deltaSeconds) override
    {
        if (left <= 0.0f)
            return;
        left -= deltaSeconds;
        if (left > 0.0f)
            entity().getOrAdd<aegis::Tint>().emissive = color * (strength * left / duration);
        else
            entity().remove<aegis::Tint>();
    }
};
```

- **`color` only darkens:** its channels go from 0 to 1, so a red one on a blue surface gives black. `emissive`
  brightens whatever the surface's color is, and blooms like a material's.
- **The nearest one counts.** A `Tint` on a part replaces the one of the whole object for that part and what is
  below it; the two don't multiply.
- **It counts for meshes and skinned meshes.** Billboards, decals and particles have a color of their own. The
  alpha stays too: `setHidden` hides an object, a `Tint` doesn't fade it.

## Materials one sees through

A material's `alphaMode` picks how it covers what is behind it:

| `alphaMode` | What it does | For |
|---|---|---|
| `opaque` (the default) | ignores alpha | walls |
| `mask` | leaves out what is below the cutoff | leaves, fences |
| `blend` | covers by its alpha | glass |
| `additive` | adds its color, scaled by its alpha | shields, holograms |
| `premultiplied` | covers by its alpha, and its color is already multiplied by it | fire with smoke |

The last three blend: they are drawn after everything opaque, object by object from back to front, so
two that cut through each other show in the wrong order.

The sample's shield is additive: a black `albedo`, so that the lamps add next to nothing, a blue
`emissive`, and an `alpha` for how strong it is. An additive surface only brightens, so it is hard to
see in front of a bright wall.

## The sample's shot, step by step

`Weapon` sits on the view model and fires on the input action `Fire`:

1. It casts a ray from the main camera along its forward (`physics::raycast`).
2. Where that hits, it spawns `prefabs/impact.scene`, facing into the surface: the decal, and the sparks
   and smoke, which are turned round to fly back out. On an entity with a `DynamicTag` the impact is
   that entity's child.
3. It spawns `prefabs/tracer.scene` from the drawn muzzle to the hit.
4. It shows the muzzle flash, which is hidden between shots, for 0.05 s.

Both prefabs end themselves (`Expire`). `aegis-test --headless --shots` plays the scene and checks the
impacts, the tracers and the flash, and that no entity stays behind.

## Different surfaces

The sample leaves the same impact everywhere. A game that wants dust from stone and sparks from steel
tells them apart by a component of its own on the entity the ray hit; the engine has no such component:

```cpp
struct Surface
{
    AEGIS_FIELD(impact) aegis::assets::AssetRef<aegis::serialize::Scene> impact; // What a shot leaves on it
};

// In the game's registerTypes
types.component<Surface>("Surface");

// In the weapon
const auto& prefab = registry.has<Surface>(hit.entity) ? registry.get<Surface>(hit.entity).impact : impact;
```

`RayHit::entity` is the entity of the body, so the component goes beside the `Collider`, not on a child
that holds the mesh.
