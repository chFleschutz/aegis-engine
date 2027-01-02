# One object's look is a component with fixed fields, not a material of its own

Decided 2027-01-02.

A script that makes one object flash, or marks the one that is chosen, gives it a `Tint`: a `color` that multiplies the
surface's and an `emissive` added to it, for the entity and everything below it. The materials stay shared and unchanged.
The renderer carries the two in each instance, packed into 8 bytes, and one shader function applies them for every surface
shader (`applyTint` in `shaders/modules/surface.slang`). → [#1360](https://github.com/chFleschutz/aegis-engine/issues/1360).

Why: a component is saved like any other, needs no material that the game has to name, and ends by being removed. Its fixed
fields mean the same on every material template, and they fit into the instance, so a static object stays static and its
draw batch stays whole.

## Considered options

- **A copy of the material for the object** (`AssetLibrary::copyMaterial`): its ID is made up for the run, so a save game
  that holds it can't find it again, and an object of ten meshes needs ten copies and the ten materials to go back to.
  It stays for a game that wants to change another parameter, and makes the copy again after a load.
- **Parameters of the material per object**, by name: each template has its own, the component would hold a list of values
  that only fit some of the object's materials, and every instance needed a parameter block of its own.
- **Tints that multiply down the hierarchy**: a part could then not keep its own look while the whole object flashes.

## Consequences

- `color` holds 0 to 1 and can only darken; `emissive` is what brightens.
- The push constants of both CPU-driven techniques are full at 128 bytes: the next value per draw needs a buffer.
- Alpha is left out, so an object can't fade by its `Tint`. Billboards, decals and particles have colors of their own.
