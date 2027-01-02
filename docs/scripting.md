# Scripting: how a game's behaviour is written

How to write a script, in the order a game meets things: from the first file to saving and changing
scenes. Part 10 lists the warnings a script can cause and what each one means. The comments in
`aegis/scripting/script.cppm`, `aegis/world/game_entity.cppm` and `aegis/physics/` are the reference;
the terms (**script**, **entity**, **fixed step**, **state field**, **holder** ...) are defined in
[`GLOSSARY.md`](../GLOSSARY.md#world). The samples' scripts are in `games/examples/`, each named here
where it shows more.

1. [A first script](#1-a-first-script)
2. [Fields](#2-fields)
3. [The hooks](#3-the-hooks)
4. [Entities](#4-entities)
5. [Spawning and destroying](#5-spawning-and-destroying)
6. [Physics](#6-physics)
7. [UI](#7-ui)
8. [Sound and animation](#8-sound-and-animation)
9. [Saving, game state and scenes](#9-saving-game-state-and-scenes)
10. [What goes wrong](#10-what-goes-wrong)
11. [Seeing what a script does](#11-seeing-what-a-script-does)

## 1. A first script

A script is a class that derives from `aegis::Script`. It is attached to an entity, and the engine
calls its hooks. This is a whole source file:

```cpp
#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace examples
{
/// @brief Turns its entity around the up axis
class Spin : public aegis::Script
{
public:
    AEGIS_FIELD(speed, .unit = "rad/s") float speed{ 1.0f };

    void onUpdate(float deltaSeconds) override
    {
        auto& transform = entity().get<aegis::Transform>();
        transform.rotation *= aegis::math::Quat::fromAxisAngle(aegis::math::worldUp, speed * deltaSeconds);
    }
};

void registerSpin(aegis::GameTypes& types)
{
    types.script<Spin>("Spin");
}
}
```

- **The include comes before the imports,** and `import std;` is the first import. `aegis.game` has
  everything a script uses; the standard library comes from `std` alone, so include no standard header.
- **Registering:** the game module's `registerTypes` lists every type of the game, or calls a function
  per file that does, as `games/examples/game.cpp` does. The name (`"Spin"`) is what scene files and
  save games store. The file also goes into `SOURCES` of the game's `aegis_add_game`. What a game
  module is: [`games/README.md`](../games/README.md).
- **Attaching it in the editor:** select the entity in `<Game>-Editor`, press "Add..." in the Inspector
  and pick the script. Its fields appear in the section "Scripts" and are saved with the scene. Scripts
  run only while the game plays, never while it is edited. An entity can have several scripts; they run
  in the order they were attached.

In a scene file, a script stands beside the entity's components:

```json
"scripts": [ { "Spin": { "speed": 2 } } ]
```

**Names.** What a script names most is in `aegis::` itself (`Entity`, `Transform`, `RigidBody`, `Scene`,
`Key` ...). What it calls is grouped by what it acts on: `aegis::physics`, `aegis::audio`,
`aegis::animation`, `aegis::particles`, `aegis::ui`, `aegis::debug_draw`, `aegis::math`.

**Units.** Meters, seconds, kilograms and radians (`math::radians(50.0f)` converts degrees). The world is
right-handed with z up: `math::worldRight` is +x, `math::worldForward` is +y and `math::worldUp` is +z.

**Maths a script keeps needing:** `math::moveTowards(from, to, distance)` steps a number or a vector towards a
target without passing it, `math::clampLength(v, maximum)` shortens a vector that is too long, and
`math::lookRotation(direction)` is the rotation that faces along a direction.

## 2. Fields

A **registered field** is a member that the editor shows and files keep. Declare it with `AEGIS_FIELD`, on
the line of the member:

```cpp
class Turret : public aegis::Script
{
public:
    AEGIS_FIELD(range, .min = 0.0, .max = 50.0, .unit = "m") float range{ 20.0f };
    AEGIS_FIELD(shotsPerBurst, .min = 1.0) std::int32_t shotsPerBurst{ 3 };
    AEGIS_FIELD(action, .tooltip = "The input action that fires") std::string action{ "Fire" };
    AEGIS_FIELD(target) aegis::EntityRef target;
    AEGIS_FIELD(shell) aegis::AssetRef<aegis::Scene> shell;
    AEGIS_FIELD(shotsFired, .state = true) std::int32_t shotsFired{ 0 };

private:
    float m_cooldown{ 0.0f }; // No field: neither shown nor saved
};
```

- **The first argument is the member's name.** The options after it are `.min`, `.max`, `.step`, `.unit`,
  `.tooltip`, `.group`, `.advanced`, `.readOnly`, `.widget`, `.state` and `.formerly`, in any subset but in
  the order of `reflect::FieldOptions`: `widget`, `min`, `max`, `step`, `unit`, `readOnly`, `tooltip`,
  `group`, `advanced`, `state`, `formerly`. Limits are doubles and guide only the editor: a file or a
  script can still store a value outside them.
- **Types:** `bool`, every integer type, `float`, `double`, `std::string`, `math::Float2`, `Float3`, `Float4`,
  `math::Quat`, `EntityRef`, `AssetRef<T>`, `Timer`, and an enum whose names are given (below). No lists and no other
  structs.
- **`EntityRef` names another entity** of the scene, chosen in the Inspector. It is an ID, not the entity:
  `find(target)` gives the entity, in the hook that needs it (part 4).
- **`AssetRef<T>` names an asset** that loads with the scene: `aegis::Scene` (a prefab or a level),
  `aegis::AudioClip`, `aegis::AnimationClip`, `aegis::UiDocument`. Pass the field itself to the call that
  uses it (`spawn(shell)`).
- **`Timer`** is a wait (part 3), always a state field, so that a loaded save game goes on with it.
- **A state field** (`.state = true`) is what the script did so far: save games keep it, scene files don't,
  and the Inspector shows it read-only. `onCreate` runs again in a loaded save game, so whatever must not
  happen twice, or must go on where it was, is a state field: a door that has opened, seconds that have
  passed, how many were spawned.

**What the macro can't say goes into `describe`,** a public static function:

```cpp
enum class Mode
{
    Loop,
    Once,
};
}

template<>
struct aegis::reflect::EnumNames<examples::Mode>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, examples::Mode>>({
        { "Loop", examples::Mode::Loop },
        { "Once", examples::Mode::Once },
    });
};

namespace examples
{
class Siren : public aegis::Script
{
public:
    AEGIS_FIELD(mode) Mode mode{ Mode::Loop };
    AEGIS_FIELD(pause, .min = 0.0, .unit = "s", .formerly = "delay") float pause{ 1.0f };

    static void describe(auto& type)
    {
        type.template needs<aegis::AudioSource>();
        type.select("pause").activeWhen("mode", Mode::Loop); // Shown and saved only for a loop
    }
};
```

- **`needs<T>()`** names a component the script can't work without (the `template` is required). Attaching the
  script in the editor adds it. While the entity lacks it, **no hook of the script runs**, `onDestroy`
  included, and a warning says so once. So the hooks use `entity().get<T>()` without a check. A script that
  has to clean up in `onDestroy` in any case doesn't use `needs` and checks itself, as
  `FirstPersonController` (`first_person.cpp`) does.
- **An enum** needs its names, in the namespace `aegis::reflect`, before the class that has the field.
- **Renaming:** files hold the field's name. Rename the member and give the old name as `.formerly`, and the
  files written before still load. A renamed type keeps its old name with `type.alias("OldName")`.

Components and other structs of the game declare their fields the same way:

```cpp
struct Health
{
    AEGIS_FIELD(value, .min = 0.0) float value{ 100.0f };
};

void registerHealth(aegis::GameTypes& types)
{
    types.component<Health>("Health");
}
```

Why the macro repeats the name:
[`0024-declared-fields-repeat-their-name.md`](adr/0024-declared-fields-repeat-their-name.md).

## 3. The hooks

| Hook | Called | For |
|---|---|---|
| `onCreate()` | once, before the script's first other hook; again in a loaded save game | reading the scene, preparing |
| `onFixedUpdate(float stepSeconds)` | once per fixed step, 1/60 s each: none, one or several per frame | forces, a character's walk, moving kinematic bodies, anything that must not depend on the frame rate |
| `onUpdate(float deltaSeconds)` | once per frame, after the frame's steps | input, UI, the camera, reacting to contacts |
| `onDestroy()` | once, before the entity goes, with the entity still whole | giving back what the script took |

Override those the script needs, and leave out the name of a parameter the hook doesn't use:
`void onUpdate(float) override`.

```cpp
class Hover : public aegis::Script
{
public:
    AEGIS_FIELD(thrust, .unit = "N") float thrust{ 30.0f };
    AEGIS_FIELD(kick, .unit = "N s") float kick{ 4.0f };

    void onFixedUpdate(float) override
    {
        if (input().action("Thrust").down())
            aegis::physics::addForce(entity(), aegis::math::worldUp * thrust); // Acts for this step
    }

    void onUpdate(float) override
    {
        if (input().action("Kick").pressed())
            aegis::physics::addImpulse(entity(), aegis::math::worldForward * kick);
    }
};
```

- **Input** is read by the names the project gives its actions and axes (`"input"` in `project.aegis`):
  `input().action("Jump")` has `down()`, `pressed()` and `released()`, and `input().axis("MoveX")` is a value
  from -1 to 1. `input().axis2("MoveX", "MoveY")` reads two as a `math::Float2` at most 1 long.
  `input().keyPressed(aegis::Key::F5)` reads a key itself. `down()` is true as long as it is
  held, `pressed()` once per press.
- **Input and events are right in every hook.** In `onUpdate`, `pressed()` and `events<T>()` tell what happened
  since the last frame, in `onFixedUpdate` since the last step. So a press reaches exactly one step, whether
  the frame ran none or three. Read one in one hook only: a script that asks in both gets it in both.
- **Events** are plain structs for everyone in the world who listens: `emit(Alarm{ ... })` sends one, and
  `for (const auto& alarm : events<Alarm>())` reads those of the last update. They need no registration.
- **Time:** `time().elapsedSeconds` is the world's clock. `time().steps` counts its fixed steps, and
  `time().simulatedSeconds()` is their time, the same at any frame rate: for what follows the clock and doesn't wait,
  like a platform that goes to and fro.
  `setTimeScale(0.0f)` pauses: no fixed step runs, and `onUpdate` goes on with a delta of 0. What must move
  in a pause uses `time().unscaledDeltaSeconds`.
- **Waiting** is a `Timer`, which the script starts and ticks itself:

```cpp
// Silent for 'delay' seconds, then it sounds once every 'interval'
class Klaxon : public aegis::Script
{
public:
    AEGIS_FIELD(delay, .min = 0.0, .unit = "s") float delay{ 2.0f };
    AEGIS_FIELD(interval, .min = 0.1, .unit = "s") float interval{ 0.5f };
    AEGIS_FIELD(wait, .state = true) aegis::Timer wait;

    static void describe(auto& type) { type.template needs<aegis::AudioSource>(); }

    void onCreate() override
    {
        if (!wait.started()) // In a loaded save game it goes on where it was
            wait.start(delay);
    }

    void onFixedUpdate(float stepSeconds) override
    {
        if (!wait.tick(stepSeconds))
            return;
        aegis::audio::play(entity());
        wait.repeat(interval);
    }
};
```

`tick` is true once, in the tick the timer runs out in. `start` again counts from now, `repeat` from the moment it ran
out, so the intervals stay even at any frame rate. `stop` ends it, and `running()`, `started()` and `left()` tell how it
stands. Tick it in one hook: in `onFixedUpdate` it runs out in the same step at any frame rate, in `onUpdate` in the
frame that reaches it. In a pause it stands still in both. A script that destroys its entity at the end asks for
`!wait.running()` after the tick, as `expire.cpp` does: `destroy()` waits for the next update, and a game saved before
that would load with a timer that never ends again. `Target` (`games/examples/weapon.cpp`) waits with two: one for its
flash, one for its return.

- **A change over time** is how far it has come, in a state field, moved on by the hook's seconds and stopped
  exactly at its end:

```cpp
class Dimmer : public aegis::Script
{
public:
    AEGIS_FIELD(seconds, .min = 0.0, .unit = "s") float seconds{ 2.0f };
    AEGIS_FIELD(intensity) float intensity{ 800.0f };
    AEGIS_FIELD(age, .state = true) float age{ 0.0f };

    static void describe(auto& type) { type.template needs<aegis::PointLight>(); }

    void onUpdate(float deltaSeconds) override
    {
        age = std::min(age + deltaSeconds, seconds);
        const float done = seconds > 0.0f ? age / seconds : 1.0f;
        entity().get<aegis::PointLight>().intensity = intensity * (1.0f - done);
    }
};
```

A constructor can't use the script's members (`entity()`, `input()` ...): they assert until it is attached.
A field named like a member hides it: with a field `quit`, call `Script::quit()`; and
`const auto& input = input();` doesn't compile, so give the local another name.

## 4. Entities

`entity()` is the script's own, and every call that looks for one gives an `aegis::Entity`: a small value that
knows its world. **It is true while the entity lives** and false for none or for one that is gone, which then
has nothing and does nothing: `tryGet` and `script` give null, `has` says no, and only `get`, `add` and
`getOrAdd` assert.

```cpp
class Armor : public aegis::Script
{
public:
    AEGIS_FIELD(strength, .min = 0.0) float strength{ 50.0f };

    // Called by other scripts
    void hit(float damage)
    {
        strength -= damage;
        if (strength <= 0.0f)
            entity().destroy();
    }
};

class Laser : public aegis::Script
{
public:
    AEGIS_FIELD(target) aegis::EntityRef target;
    AEGIS_FIELD(reach, .min = 0.0, .unit = "m") float reach{ 10.0f };
    AEGIS_FIELD(damagePerSecond) float damagePerSecond{ 20.0f };

    void onUpdate(float deltaSeconds) override
    {
        const auto enemy = find(target);
        if (!enemy || aegis::math::distance(enemy.worldLocation(), entity().worldLocation()) > reach)
            return;
        if (auto* armor = enemy.script<Armor>())
            armor->hit(damagePerSecond * deltaSeconds);
    }
};
```

- **Components:** `get<T>()` is the component, which the entity must have (it asserts otherwise);
  `tryGet<T>()` is a pointer, null without one; `has<T>()` asks. `add<T>(...)`, `getOrAdd<T>()` and
  `remove<T>()` change what it has.
- **Another entity's script:** `enemy.script<Armor>()` is the script or null, and its public methods act on its
  own entity. They may be called before its `onCreate`. The class must be known there, so scripts that call
  each other go into one source file, as `Weapon` and the `Target` it hits do (`games/examples/weapon.cpp`).
- **Adding a script:** `addScript<T>()` gives an entity another script while the game plays, and returns it, so that its
  fields can be set: `if (auto* mover = entity().addScript<Oscillator>()) mover->period = 2.0f;`. Its `onCreate` comes
  when the scripts run next: for the script's own entity later in the same step or update, for another entity at the
  latest in the next one. What is set before the running hook ends is there by then. A save game keeps the script with
  its fields. Each call adds one more, so a script that wants one asks `script<T>()` first, in `onCreate` above all,
  which runs again in a loaded save game. `Target` gives itself its `Oscillator` this way, the first time it comes back.
- **Finding:** `find(reference)` for an `EntityRef` field, `find<A, B>()` for the first entity with these
  components (`find<aegis::MainCamera>()`), `findAll<A, B>()` for all of them.
- **The hierarchy:** `parent()`, `children()`, `subtree()` (itself and everything below), `setParent(other)`, and
  `firstWith<T>()`: itself or the first entity below it that has a `T`.
- **Where it is:** its `Transform` (`location`, `rotation`, `scale`) is **relative to its parent**. Its place in the
  world is `worldLocation()`. Where the direction counts too, use
  `aegis::world::globalFromTransforms(world(), entity())`, which has `location()`, `rotation()`, `forward()`,
  `right()` and `up()` in world space and is right at once. The component `GlobalTransform` has the same, but
  as of the end of the last frame.
- **Writing the `Transform` moves the entity** and what is below it, unless physics moves it (part 6).
- **Writing the `MeshRenderer` changes what is drawn:** set its `mesh` or `material` and the entity shows it from the
  next frame on. While the new one is still loading, or with none set, the entity is not drawn. Changing a parameter
  of the material changes every entity that uses it.
- **Hiding:** `setHidden(true)` hides the entity and everything below it from the next frame on: meshes with their
  shadows, billboards, decals, particles, point and spot lights. `setHidden(false)` shows it again. Everything else goes
  on meanwhile: scripts, physics, sounds, and rays still hit it. `hidden()` is what the entity was set to itself: one
  below a hidden entity answers false and isn't drawn either. A save game keeps it, and a scene file can start with it
  (the component `Hidden`). The editor shows a hidden entity until play starts. `Target` hides while it is shot down, and
  asks `hidden()` in `hit()`, since rays still hit it.
- **Tinting:** a `Tint` on an entity changes how its meshes and those of everything below it look, from the next frame
  on, and nothing else that uses their materials. `color` multiplies the surface's color and can only darken;
  `emissive` is light the surface gives off on top, and brightens. `getOrAdd<aegis::Tint>()` and write its fields;
  `remove<aegis::Tint>()` takes it back. A `Tint` further down replaces the one above for what is below it. A save game
  keeps it, a scene file can hold it, and the editor shows it while you edit. [`effects.md`](effects.md#an-object-that-flashes)
  has the flash of a hit object, and `Target` one that stays as bright until its timer runs out.
- **Keep the `Entity`, not the pointers.** An `Entity` may be a member. A pointer or reference from `get`,
  `tryGet`, `script` or `addScript` is for the running hook: in the next update the entity may be gone. An entity that a
  save game must find again is an `EntityRef` state field: `EntityRef{ other.get<aegis::StableId>() }`.

## 5. Spawning and destroying

A **prefab** is a scene file, named by an `AssetRef<aegis::Scene>` field. `spawn` creates an instance of it at
once and returns its **holder**: a new, empty entity that the prefab's entities are below. **The holder has none
of their components.** `firstWith<T>()` finds the one that does:

```cpp
class CrateChute : public aegis::Script
{
public:
    AEGIS_FIELD(crate) aegis::AssetRef<aegis::Scene> crate;
    AEGIS_FIELD(interval, .min = 0.1, .unit = "s") float interval{ 3.0f };
    AEGIS_FIELD(push, .unit = "m/s") float push{ 2.0f };
    AEGIS_FIELD(wait, .state = true) aegis::Timer wait;

    void onCreate() override
    {
        if (!wait.started())
            wait.start(interval);
    }

    void onUpdate(float deltaSeconds) override
    {
        if (!wait.tick(deltaSeconds))
            return;
        wait.repeat(interval);

        const auto at = aegis::world::globalFromTransforms(world(), entity());
        const auto holder = spawn(crate, {}, { .location = at.location(), .rotation = at.rotation() });
        const auto body = holder.firstWith<aegis::RigidBody>(); // The crate itself, below the holder
        aegis::physics::setLinearVelocity(body, at.right() * push);
    }
};
```

- **`spawn(prefab, parent, transform)`:** the transform is the holder's, relative to the parent. With `{}` for the
  parent the instance stands on its own, so the transform is in world space: that is how something starts at
  the script's entity and doesn't follow it. With `entity()` as the parent it moves along.
- **It can be used at once.** The entities and components exist when `spawn` returns, and a body can be
  pushed in the same hook, although the next fixed step makes it.
- **Its scripts start later:** their `onCreate` comes the next time the scripts run, in the next fixed step or
  update. What the spawner sets on them before its hook ends is there by then.
- **A model file** (`.gltf`) that still loads gives a holder without entities, which come later. Scene files
  are there at once.
- **If it can't,** it warns and returns an entity that is false. Everything done with that does nothing, so the
  script above checks nothing.
- **`create("Name", transform)`** makes an empty entity, for what the code builds itself.
- **Spawn only once:** an `Entity` is false again when its entity is gone, so `if (!m_pet) m_pet = spawn(pet);`
  spawns a second one after the first is destroyed. Where that is wrong, remember in a `bool` state field that
  it was done.

**`destroy()`** ends an entity and everything below it **at the start of the next update**, so the running hook
can still use it. Its scripts get `onDestroy`. Until then their hooks still run: a script that destroys its
entity in `onFixedUpdate` may see another step. Destroy a prefab's holder to get rid of the whole instance; the
body alone leaves an empty holder behind (`expire.cpp` shows how a prefab removes itself with its holder).

## 6. Physics

An entity takes part in physics through its components:

| Components | It is | Who moves it |
|---|---|---|
| `Collider` | a static body: walls, floors | nobody: the body stays where it was made, whatever the `Transform` says |
| `Collider` with `sensor` on | a region that notices who enters, and stops nobody | nobody, or a script if it has a `Kinematic` `RigidBody` |
| `Collider` + `RigidBody`, `Kinematic` | a platform, a door, a lift | a script, by writing its `Transform`; it pushes dynamic bodies |
| `Collider` + `RigidBody`, `Dynamic` | a crate, a ball | gravity, collisions, and a script through velocities, forces and impulses |
| `CharacterController` | a walking character, without a `Collider` | a script, by setting `desiredVelocity` |

**Contacts.** `contactsBegan(entity())` gives what the entity's body began to touch, each contact once.
`contact.other` is the other entity:

```cpp
// On a sensor: a character that walks in is thrown up
class Trampoline : public aegis::Script
{
public:
    AEGIS_FIELD(speed, .unit = "m/s") float speed{ 8.0f };
    AEGIS_FIELD(vip) aegis::EntityRef vip; // Flies twice as high

    void onUpdate(float) override
    {
        for (const auto& contact : aegis::physics::contactsBegan(entity()))
        {
            if (!contact.other.has<aegis::CharacterController>())
                continue;
            const float height = contact.other == find(vip) ? 2.0f : 1.0f;
            aegis::physics::setLinearVelocity(contact.other, aegis::math::worldUp * (speed * height));
        }
    }
};
```

`contactsEnded` gives the entities it stopped touching; one of them may be gone by then, and so false. Whether
one certain entity touched it is a line:
`std::ranges::contains(physics::contactsBegan(entity()), find(player), &physics::Contact::other)`. An empty
`player` matches no contact, so it needs no check. A sensor
notices dynamic and kinematic bodies and characters, any other static body only dynamic ones and characters.

**Rays and overlaps** ask what is where, now:

```cpp
class Eye : public aegis::Script
{
public:
    void onUpdate(float) override
    {
        namespace physics = aegis::physics;
        const auto eye = aegis::world::globalFromTransforms(world(), entity());
        const auto hit = physics::raycast(world(), eye.location(), eye.forward(), { .maxDistance = 20.0f, .ignore = entity(), .layers = { "Enemy", "Default" } });
        if (hit)
            aegis::log::info("It sees {}, {} m away", hit->entity.name(), hit->distance);

        for (const auto body : physics::overlapSphere(world(), eye.location(), 3.0f, { .ignore = entity() }))
            aegis::log::info("{} is close", body.name());
    }
};
```

The options may be left out, all or some. The collision layers are the project's (`"physics"` in
`project.aegis`), and a `Collider` names its own in `layer`.

**Moving a body** depends on its kind:

- **Dynamic:** `setLinearVelocity` sets its velocity in m/s, whatever its mass. `addImpulse` pushes it once, and
  the mass counts (velocity changes by impulse / mass). `addForce` acts for one step, so it is called in every
  `onFixedUpdate`. All of them are in world space. A `Transform` a script writes is overwritten.
  One that starts inside another body is pushed out of it: spawn a shot in front of the shooter, or give the
  two `layer`s that the project file lets pass through each other (`"ignore"`).
- **Kinematic:** write its `Transform`, in `onFixedUpdate`, so that it moves evenly and pushes what it meets with
  the right speed. It takes no velocity and no force.
- **Somewhere else at once:** `teleport(entity, location)`, for a dynamic or kinematic body or a character. It
  keeps its velocity; set it to zero for a respawn.
- **Static:** it doesn't move. What is to move needs a `RigidBody`.

```cpp
// A platform that goes to and fro; its RigidBody is Kinematic
class Ferry : public aegis::Script
{
public:
    AEGIS_FIELD(path) aegis::math::Float3 path{ 4.0f, 0.0f, 0.0f };
    AEGIS_FIELD(period, .min = 0.1, .unit = "s") float period{ 6.0f };
    AEGIS_FIELD(age, .state = true) float age{ 0.0f };
    AEGIS_FIELD(start, .state = true) aegis::math::Float3 start{ 0.0f };
    AEGIS_FIELD(started, .state = true) bool started{ false };

    void onFixedUpdate(float stepSeconds) override
    {
        auto& location = entity().get<aegis::Transform>().location;
        if (!std::exchange(started, true))
            start = location;
        age += stepSeconds;
        location = start + path * (0.5f - 0.5f * std::cos(age / period * 2.0f * std::numbers::pi_v<float>));
    }
};
```

**A character** walks by `desiredVelocity`, set in every step; the part of it along the up axis is a jump, which
counts only on the ground:

```cpp
class Walker : public aegis::Script
{
public:
    AEGIS_FIELD(speed, .unit = "m/s") float speed{ 4.0f };
    AEGIS_FIELD(jumpSpeed, .unit = "m/s") float jumpSpeed{ 5.0f };

    static void describe(auto& type) { type.template needs<aegis::CharacterController>(); }

    void onFixedUpdate(float) override
    {
        const auto& transform = entity().get<aegis::Transform>();
        auto& controller = entity().get<aegis::CharacterController>();
        const auto move = input().axis2("MoveX", "MoveY"); // At most 1 long: a diagonal is no faster
        controller.desiredVelocity = (transform.right() * move.x + transform.forward() * move.y) * speed;
        if (controller.grounded && input().action("Jump").pressed())
            controller.desiredVelocity += aegis::math::worldUp * jumpSpeed;
    }
};
```

Its location is its feet. `characterGround` tells what it stands on, `resizeCharacter` lets it duck, and
`first_person.cpp` has it all: looking, sprinting, sliding and running along walls.

**In the `onCreate` of a scene's start the physics hasn't begun:** rays hit nothing, and velocities, forces and
`teleport` fail with a warning. Do it in the first `onFixedUpdate`, or give the `RigidBody` an `initialVelocity`.

## 7. UI

A UI document on an entity's `UiCanvas` shows controls. A script names one by the canvas's entity and its
**control path**, the names from below the root on (`"Menu/Items/Resume"`):

```cpp
// On the pause menu's entity, whose UiCanvas is hidden and modal
class SimplePause : public aegis::Script
{
public:
    static void describe(auto& type) { type.template needs<aegis::UiCanvas>(); }

    void onUpdate(float) override
    {
        auto& canvas = entity().get<aegis::UiCanvas>();
        if (!canvas.visible)
        {
            if (input().action("Pause").pressed())
                show(true);
            return;
        }

        if (aegis::ui::pressed(entity(), "Menu/Resume") || aegis::ui::cancelled(entity()))
            show(false);
        if (const auto volume = aegis::ui::valueChanged(entity(), "Menu/Volume"))
        {
            playerData<aegis::PlayerSettings>().masterVolume = *volume;
            applyPlayerSettings();
        }
        if (auto* label = aegis::ui::find<aegis::ui::Label>(entity(), "Menu/Time"))
            label->setText(std::format("{:.0f} s", time().elapsedSeconds));
    }

private:
    void show(bool visible) const
    {
        entity().get<aegis::UiCanvas>().visible = visible;
        setTimeScale(visible ? 0.0f : 1.0f);
        setCursorMode(visible ? aegis::CursorMode::Normal : aegis::CursorMode::Captured);
    }
};
```

- **`ui::find<T>(canvas, path)`** is the control, or null while the document still loads and after a warning for a
  wrong path. Ask again in each hook instead of keeping the pointer.
- **What happened** tell `ui::pressed`, `ui::valueChanged`, `ui::textSubmitted`, `ui::itemActivated` and
  `ui::cancelled` (Escape on a modal canvas), each once. They don't warn about a wrong path.
- **A modal canvas takes the keyboard and the mouse** while it shows: the other scripts' actions read as up.

Documents, controls and focus: [`game-ui.md`](game-ui.md#scripts). More of a menu: `pause_menu.cpp` and
`game_flow.cpp`.

## 8. Sound and animation

```cpp
class Gong : public aegis::Script
{
public:
    AEGIS_FIELD(hit) aegis::AssetRef<aegis::AudioClip> hit;
    AEGIS_FIELD(swing) aegis::AssetRef<aegis::AnimationClip> swing;

    void onUpdate(float) override
    {
        if (!input().action("Use").pressed())
            return;
        aegis::audio::playAt(world(), hit, entity().worldLocation()); // Once, at a place
        aegis::animation::crossFade(entity(), swing, 0.2f);           // On the entity's Animator
        aegis::particles::burst(entity(), 30);                        // From its ParticleEmitter
    }
};
```

- `audio::play(entity())` starts the entity's `AudioSource`, `audio::play(world(), clip, { ... })` a sound of its own
  (a bus, a pitch, a loop), and `audio::playMusic(world(), clip)` the level's music: [`audio.md`](audio.md).
- `animation::play(entity(), clip)` switches at once, `crossFade` over some seconds, `stop` holds the pose. `blendClips`
  mixes a walk and a run by the speed, `playLayer` plays a clip on a part of the body, and the events
  `ClipMarkerReached` and `ClipFinished` tell of a footstep and of a clip's end: [`animation.md`](animation.md).
- Flashes, sparks and bullet holes: [`effects.md`](effects.md).

Like the physics calls, these warn by themselves and return something false when they can't do it, so a script
checks nothing around them. Why:
[`0026-calls-for-scripts-report-their-own-failures.md`](adr/0026-calls-for-scripts-report-their-own-failures.md).

## 9. Saving, game state and scenes

Where something is kept decides how long it lasts:

| What | Kept in | Lasts |
|---|---|---|
| what one entity did | a state field of its script or component | until its scene goes; in save games |
| what the game knows across scenes: the score, the level picked | **game state**: a struct, `types.gameState<T>("T")` | until the game ends; in save games |
| what the player keeps between runs: a best time, options | **player data**: a struct, `types.playerData<T>("T")` | in a file of its own, `T.json` |

Both kinds are plain structs with fields, one instance each, which a script reads and writes directly:

```cpp
struct Journey
{
    AEGIS_FIELD(levelsDone) std::int32_t levelsDone{ 0 };
};

struct Record
{
    AEGIS_FIELD(mostLevels) std::int32_t mostLevels{ 0 };
};

class LevelEnd : public aegis::Script
{
public:
    AEGIS_FIELD(next) aegis::AssetRef<aegis::Scene> next;

    // Called by the script that finds the level finished
    void finish() const
    {
        auto& journey = gameState<Journey>();
        ++journey.levelsDone;

        auto& record = playerData<Record>();
        record.mostLevels = std::max(record.mostLevels, journey.levelsDone);
        savePlayerData<Record>(); // Without this the change ends with the run

        loadScene(next);
    }

    void onUpdate(float) override
    {
        if (input().keyPressed(aegis::Key::F5))
            saveGame("quick");
        if (input().keyPressed(aegis::Key::F9))
            loadGame("quick");
        for (const auto& finished : events<aegis::SaveGameFinished>())
        {
            if (!finished.ok)
                aegis::log::warn("The quick save failed: {}", finished.message);
        }
    }
};

void registerLevelEnd(aegis::GameTypes& types)
{
    types.gameState<Journey>("Journey");
    types.playerData<Record>("Record");
    types.script<LevelEnd>("LevelEnd");
}
```

- **Ask again each time** (`gameState<T>()`) instead of keeping the reference. Both assert for a type that isn't
  registered.
- **`saveGame(slot)` and `loadGame(slot)`** save the world with the game state, and bring it back. A slot is a name
  of letters, digits, `_` and `-`. Neither happens at once: a `SaveGameFinished` event tells how it went. A
  load replaces every entity, this script's too, and `onCreate` runs again with the saved state fields.
- **`loadScene(scene)`** replaces the entities once the update is over, and the time scale goes back to 1. The same
  scene again: `if (const auto current = scene()) loadScene(*current);`. `quit()` ends the game. A
  `SceneChangeFinished` event in the new scene says whether it worked.
- **The player's options** are player data of the engine's: `playerData<aegis::PlayerSettings>()`, then
  `applyPlayerSettings()` and `savePlayerData<aegis::PlayerSettings>()`. Rebinding inputs:
  [`games/README.md`](../games/README.md).

## 10. What goes wrong

The engine warns in the log, in most cases once per entity and reason, and names the entity. The warnings a script meets,
with `…` for what changes:

| Warning | What it means |
|---|---|
| `… on '…' doesn't run: the entity has no …, which the script needs` | The script's `needs` isn't met, so no hook runs. Add the component. |
| `Cannot add the script …: …` | `addScript<T>()` gave null. The type isn't registered (`types.script<T>("T")`), or it needs a component that isn't. |
| `Cannot add a script: …` | The same, for an entity that is null, gone or being destroyed (a script's `onDestroy` is running), or a world made without the engine, which has no type registry. |
| `Cannot spawn scene …: …` | The prefab field is empty or its file doesn't load (the reason follows), or the parent is gone (`its parent is not alive`). |
| `Cannot set the linear velocity: the entity is null or gone` | Also `Cannot add a force:`, `Cannot add an impulse:`, `Cannot teleport:` and so on. The entity isn't there: an empty `EntityRef`, a `firstWith` that found nothing, or one destroyed since. |
| `Cannot …: it has neither a Collider nor a CharacterController` | It has no body. After `spawn` this is the holder: use `holder.firstWith<aegis::RigidBody>()`. |
| `Cannot …: its body is static, as it has no RigidBody` | A `Collider` alone never moves. Add a `RigidBody`. |
| `Cannot …: its body is kinematic, and only a dynamic one takes forces and velocities` | Write its `Transform`, or make it `Dynamic`. |
| `Cannot …: it is a character, which takes only a linear velocity` | Use `desiredVelocity` or `setLinearVelocity`. |
| `Cannot …: the physics has not begun yet, as in the onCreate of a scene's start` | Do it in the first `onFixedUpdate`. |
| `… entities have a RigidBody and no Collider: they have no body until they get one` | Each needs a `Collider` for its shape. |
| `The entity '…' has no body: …` | Its shape can't be made, or it moves with a `Mesh` shape, which only a static body may have: use `Convex`. Every call to its body then fails with `its body could not be made, as an earlier warning says`. |
| `Cannot …: its collision mesh is still loading` | The body comes once the mesh has loaded. Try again in a later step. |
| `The entity '…' is no character: …` | Its `CharacterController` has sizes that make no capsule: the height must be more than twice the radius. |
| `The entity '…' has a CharacterController and a Collider or RigidBody: it is a character, they do nothing` | Remove them; the controller has its own capsule. |
| `The entity '…' names the unknown collision layer '…': it is on Default` | The project file has no such layer. |
| `A physics query names the unknown collision layer '…', which matches nothing` | The same, in the `.layers` of a ray or an overlap. |
| `Input: no input action named '…'` | Also `no input axis named`. The project file's `"input"` lacks the name. It is never down. |
| `Cannot find the control '…': the canvas has none at that path` | The control path is wrong. It starts below the root. |
| `Cannot find the control '…': the entity has no UiCanvas` | The first argument is the entity with the canvas, which may not be the script's. |
| `Cannot use the control '…': it is of another type than the one asked for` | `ui::find<T>` has the wrong `T`. |
| `Cannot play the entity's sound: …` | No `AudioSource`, or its clip didn't load. |
| `Cannot play a sound: …` | The same for a clip given to `play` or `playAt`. |
| `Cannot play the music: …` | The same for `playMusic`. |
| `An AudioSource does not play: …` | It had to wait for its clip, or has `playOnBegin`, and the clip didn't load. The same for music that had to wait: `The music does not play: …`. |
| `Cannot … the animation: it has no Animator` | The `Animator` may be on another entity, in a model often below. |
| `Cannot … the animation layer: it has no AnimationLayer` | The same for `playLayer` and `stopLayer`. |
| `Cannot … the animation: the clip … is not loaded: …` | The clip's field is empty, or its file didn't load (the reason follows). Also `Cannot play the animation layer:`. |
| `Cannot blend the animation: there are no points to blend between` | `blendClips` got an empty list. |
| `Cannot … the particles: it has no ParticleEmitter` | The same for `particles::play` and `burst`. |
| `Cannot draw more debug lines: the world has 65536 at a time at most` | What is drawn now is left out. Draw less, or with fewer `seconds`. |
| `Cannot set the parent: …` | One of the two is gone, or the parent is below the child. |
| `Cannot change the bindings of the input … '…': …` | A call like `setActionBindings` names no action or axis of the project, or an input that can't be bound. |
| `Failed to change the scene: …` | An error, not a warning: the scene given to `loadScene` didn't load, and the world is empty now. |
| `Cannot tell a world location: the entity is null or gone` | `worldLocation()` gave the origin. Check the entity first. |

**What doesn't warn:**

- **An assert stops a debug build** at `get<T>()` on an entity without the component, and at any use of `entity()`
  in a constructor. Use `tryGet`, or name the component in `needs`.
- **Nothing moves:** the script isn't attached, the time scale is 0, or the `Transform` belongs to a
  dynamic body or a character, whose place physics writes.
- **It is drawn elsewhere than it collides:** a `Collider` without a `RigidBody` was moved.
- **It happens twice after loading a save game:** the flag that it was done is no state field.
- **It happens every frame:** `down()` instead of `pressed()`.
- **It starts at the wrong place** below a parent: a `Transform` was read as a place in the world (part 4).

## 11. Seeing what a script does

`aegis::debug_draw` draws what a script computes as lines in the world: the ray it cast, the box it searches, the
way it wants to go. There are `line`, `box`, `sphere` and `arrow`. Each takes the world first, then the shape in world
space, then how to draw it:

```cpp
void onFixedUpdate(float) override
{
    const auto eye = entity().worldLocation();
    const auto end = eye + aegis::math::worldForward * range;
    const auto hit = aegis::physics::raycast(world(), eye, aegis::math::worldForward, { .maxDistance = range });
    aegis::debug_draw::line(world(), eye, end, { .color = { 1.0f, 1.0f, 0.0f, 1.0f } });
    if (hit)
        aegis::debug_draw::sphere(world(), hit->point, 0.1f, { .color = { 1.0f, 0.0f, 0.0f, 1.0f }, .seconds = 1.0f });
}
```

- **How long it stays:** without `seconds`, a line drawn while a fixed step runs (in `onFixedUpdate`, or the `onCreate`
  and `onDestroy` a step causes) stays until the next step, and one drawn anywhere else for that frame. So draw in
  every step or frame what should stay on screen. With `seconds` it stays that long, in scaled time: a paused game
  keeps it. Nothing has to be cleared, and a scene change removes all lines.
- **Where it shows:** in the runtime and in the editor's play, under the game's UI. Where something hides a line, it is
  drawn dimmed. In a Shipping build the calls do nothing, so they can stay in the script.
- **Behind a field:** a `bool` field switches the lines on for one entity in the Inspector, as `showRays` of `Weapon`
  (`games/examples/weapon.cpp`) does for its shots, in `scenes/target_range.scene`. It draws them from the muzzle: seen
  from the camera that casts it, the ray itself is a dot.
