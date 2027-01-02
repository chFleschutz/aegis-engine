# Audio: how a game plays sound

Which call plays which sound, and what pauses, fades and outlasts what. The comments in
`aegis/audio/` are the reference; the terms (**sound**, **one-shot**, **bus**, **music**, **streamed
clip**) are defined in [`GLOSSARY.md`](../GLOSSARY.md#audio). The samples' `scenes/audio.scene` is a
worked example of an `AudioSource`, `play`, the pause, fades and music, with the scripts
`games/examples/music_switch.cpp` and `sound_pad.cpp`; its keys are in
[`games/README.md`](../games/README.md).

A sound file is a `.wav` or `.ogg` (Vorbis) under the project's `content/`, and loads as an
`AudioClip`. A script names one through a registered field, `assets::AssetRef<assets::AudioClip>`,
set in the scene file or the editor. Everything below is in `aegis::audio`, which `import
aegis.game;` brings in; `world` is the world's registry (`Script::world()`).

## Which call plays it

| The sound | Use |
|---|---|
| belongs to an entity and follows it: a hum, an engine, a character's voice | an `AudioSource` component |
| is heard once at a place: a hit, an explosion | `playAt(world, clip, location)` |
| has no place (a menu click), needs another bus, a variation or a loop, or is moved or stopped later | `play(world, clip, desc)` |
| is the level's music | `playMusic(world, clip, desc)` |

- **`AudioSource`** starts when the world begins playing or when it is added to a playing world
  (`playOnBegin`), or when a script calls `play(entity)`. It plays one sound at a time:
  `play` again starts it over. Clear `spatial` for a sound that is heard the same everywhere.
- **`play(world, clip, desc)`** and **`playAt`** start a new sound on every call, so quick calls
  overlap. `play` returns a `SoundId`; pass it to `set`, `stop` and `isPlaying`.
- **A clip that is still loading:** an `AudioSource` and the music wait for it. `play(world, clip, desc)`
  and `playAt` don't, and return false: a shot heard seconds late is worse than none.
- **A sound that can't play** (no `AudioSource`, a clip that failed to load or was never loaded, no
  `AudioSystem`): the call logs one warning with the reason and returns false, so a script checks
  nothing. A clip that is still loading is no failure and logs nothing.
- **Where a sound with a place is heard from:** the main camera of the world that renders, for the
  sounds of every world. A view with a world or camera of its own doesn't move it.
- **Repeats that don't sound alike:** set `pitchVariation` and `volumeVariation`, in `SoundDesc` or on
  the `AudioSource`. Each play draws its own pitch and volume when it starts.

```cpp
audio::play(world(), clip, { .pitchVariation = 0.15f, .volumeVariation = 0.3f });
```

## Buses and the pause

Every sound plays on one of six buses (`Bus`), chosen when it starts. A paused game, one whose world
has a time scale of 0 (`Script::setTimeScale`), pauses three of them:

| Bus | For | While the time scale is 0 |
|---|---|---|
| `Effects` (the default) | shots, hits, steps | pauses |
| `Ambience` | hums, wind, machines | pauses |
| `Voice` | speech | pauses |
| `Music` | the music | plays on |
| `Ui` | menu clicks | plays on |
| `Master` | the whole mix, which the other five feed | plays on |

A paused sound continues where it stopped. Put a pause menu's own sounds on `Ui`, or they stay silent
until the game resumes. Slow motion (a time scale between 0 and 1) changes neither pitch nor speed.

In the editor only play mode makes sound, and pausing play pauses every bus.

## Volumes

A sound is heard at its own volume times its bus's times `Master`'s. A bus's volume is the player's
choice: `PlayerSettings` has one for each bus (`masterVolume`, `effectsVolume`, `musicVolume`,
`ambienceVolume`, `voiceVolume`, `uiVolume`), which an options menu's script changes, applies and saves:

```cpp
playerData<PlayerSettings>().musicVolume = 0.5f; // The slider's position, from 0 to 1
applyPlayerSettings();                           // Heard from the next safe point on
savePlayerData<PlayerSettings>();                // The next run starts with it
```

The bus gets the square of the slider's position, 0.25 here. A volume scales the samples, so 0.5 still
sounds more than half as loud, and a slider that set it directly would seem to do nothing for most of its
travel. The runtime applies the volumes at the start, headless too; the editor never does, so there a
bus stays at 1 unless game code sets it. For a first run with other volumes, change `PlayerSettings` in
the game's `onStartup` when `gameState().playerDataRead<PlayerSettings>()` says no file was read.

Game code can also set a bus directly, with `AudioEngine::setBusVolume` on the engine that
`GameContext::audio()` returns (a script doesn't reach it). Such a volume isn't saved,
and the player's settings replace it at the start, after `onStartup`, and at every apply. Any bus volume
belongs to the engine, not to a world, so it stays through a scene change.

## Fades

- **In:** `fadeInSeconds`, on the `AudioSource` or in `SoundDesc`. A loop fades in once, not at each
  repeat.
- **Out:** the last argument of `stop(entity, fadeSeconds)` or `stop(world, sound, fadeSeconds)`.
- **From one sound to another:** stop the one with a fade and start the other with a fade-in of the
  same length. For music, `playMusic` does both.

A sound that fades out finishes its fade even if the game pauses. One stopped while it is paused is
cut.

## Music

A world has one music track. `playMusic(world, clip, { .fadeSeconds = 2.0f })` fades it in while the
track before fades out; it loops unless `MusicDesc::loop` is false. `stopMusic(world, fadeSeconds)`
ends it, and `music(world)` says which clip plays.

**It outlasts the world's reset:** a scene change (`GameContext::loadScene`, or a script's
`Script::loadScene`) and the load of a save game (`Script::loadGame`) end every other
sound, but the music plays on without a gap. So:

- A level's script calls `playMusic` in `onCreate` without a check. If that clip plays already,
  nothing starts over; if another does, the two cross-fade.
- To keep whatever plays, check first: `MusicSwitch` starts its track only if `music(world)` is
  empty, so a loaded save game keeps the track the player switched to.
- Don't call `stopMusic` in `onDestroy` for a scene change: the engine has taken the music by then.
  Call it before the change, or let the next level's script decide.
- A save game doesn't hold the music. Loaded in a new run of the game, the level's script starts it.

## Streamed clips

A clip is decoded into memory when it loads, which suits short sounds. Three minutes of stereo take
about 69 MB that way, so mark a music track as streamed: `"streamed": true` in the `settings` of its
sidecar (`<file>.meta`). It then keeps the file's bytes in memory and is decoded as it plays. The code
that plays it stays the same.

Leave short effects decoded: every sound of a streamed clip decodes for itself, on the audio thread.
A track or two is what it is made for. What the setting does to the file and its cache is in
[`asset-system.md`](asset-system.md).

## Headless runs

A headless run opens no audio device, so nothing is heard. Sounds still start, fade, pause and end, but
the mix advances by frame time instead of in real time, the same on every machine. A test reads
`AudioEngine::stats()` instead of listening: how many sounds started, play and are paused, and the mix's
peak. A windowed run whose audio device can't start logs a warning and carries on the same way.
