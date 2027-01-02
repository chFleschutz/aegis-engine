// aegis.audio: sound through miniaudio. Clips are decoded into memory, or as they play if they are streamed, an
// AudioEngine mixes them, and an AudioSystem per world plays the world's AudioSource components and the sounds scripts start.
// miniaudio's header is included only in this module's .cpp files.
//
// Partitions:
//   :error         Error, ErrorCode, makeError and describe.
//   :decoder       decodeClip and openClip: a `.wav` or `.ogg` file's bytes into a decoded or a streamed
//                  assets::AudioClip.
//   :audio_engine  AudioEngine: the device (or none, mixed by frame time), its sounds, buses, listener and stats.
//   :audio_source  The AudioSource component and registerComponents.
//   :audio_system  AudioSystem, and for scripts play (an entity's sound, or a clip), playAt, set and stop, and the
//                  world's music: playMusic, stopMusic, and takeMusic and giveMusic around a reset. placeListener, for
//                  the world that renders.
//
// Implementation partitions, aegis.audio's own and not exported:
//   :audio_system_impl  AudioSystem::Impl: an AudioSystem's state and how it plays its world's sounds and music; and
//                       SystemAccess, through which the free functions reach it.
export module aegis.audio;

export import :audio_engine;
export import :audio_source;
export import :audio_system;
export import :decoder;
export import :error;
