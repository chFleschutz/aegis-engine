# Calls made for scripts report their own failures

Decided 2027-01-01. An exception to [0001](0001-one-error-type-per-module.md).

A call that a script makes to do something (`physics::addImpulse`, `audio::play`, `animation::crossFade`,
`particles::burst`) returns no `Error`. When it can't do it, it changes nothing, logs one warning with the reason
(`world::warnOnce`) and returns something false: a `bool`, or a `SoundId` that names no sound.
→ [#1208](https://github.com/chFleschutz/aegis-engine/issues/1208).

Why: a script can do nothing about a missing `AudioSource` but say so. With `std::expected` every sample wrote the same
`log::warn` after each call; with a bare `bool`, or nothing, the failure was missed. The call knows the reason and the
entity, so it writes the better message, once.

The rule by kind of call:

- **It does something to an entity:** it takes an `aegis::Entity`, and the warning names it. It warns once per entity and
  reason, so the message holds no value that changes from call to call: a script may fail 60 times a second.
- **It does something to the world:** it takes the registry, and the warning names what it was given, such as the clip.
- **The world lacks the system** (a `PhysicsSystem`, `AudioSystem` or `ParticleSystem`): one warning per world, whatever is
  asked of it.
- **It asks something** (`physics::linearVelocity`, `audio::isPlaying`): it never warns, since "no" is an answer.
- **It is no failure**, and logs nothing, when the call waits for something that comes (a body the next fixed step makes, a
  clip still loading), or when its false is the answer a script asks for (`physics::resizeCharacter` under a low ceiling).

Engine code, loading and saving keep `std::expected`: their callers choose what to do and add context. So do the calls
below these, such as `AudioEngine::play`, whose error the script's call turns into the warning with `describe`.

**Considered options**
- *`std::expected` everywhere, `[[nodiscard]]`:* nothing is missed, but each script writes the same lines, and a sample
  reads as error handling instead of behaviour.
- *An assert:* a missing component is a mistake in a scene file, which the editor can make at any time; it must not end
  the game.

**Consequences**
- A test or tool that wants the reason reads the log (`test_support::LogCapture`), not an error code.
- The same failure in another entity, or after a world reset, warns again.
