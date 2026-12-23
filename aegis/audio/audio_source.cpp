module aegis.audio;

import std;
import aegis.reflect;
import aegis.world;

namespace aegis::audio
{
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    auto builder = world::registerComponent<AudioSource>(types, "AudioSource");
    if (!builder)
        return std::unexpected{ builder.error() };
    builder->displayName("Audio Source")
        .category("Audio")
        .field("clip", &AudioSource::clip)
        .field("bus", &AudioSource::bus, { .tooltip = "The bus whose volume scales it; a change while it plays counts from its next play" })
        .field("volume", &AudioSource::volume, { .min = 0.0, .step = 0.05 })
        .field("pitch", &AudioSource::pitch, { .min = 0.01, .step = 0.05, .tooltip = "Playback speed: 2 is an octave up" })
        .field("pitchVariation", &AudioSource::pitchVariation, { .min = 0.0, .max = 0.95, .step = 0.01, .tooltip = "Each play's pitch is up to this fraction above or below the pitch; a change while it plays counts from its next play" })
        .field("volumeVariation", &AudioSource::volumeVariation, { .min = 0.0, .max = 0.95, .step = 0.01, .tooltip = "Each play's volume is up to this fraction below the volume; a change while it plays counts from its next play" })
        .field("fadeInSeconds", &AudioSource::fadeInSeconds, { .min = 0.0, .step = 0.1, .unit = "s", .tooltip = "Each play starts silent and reaches its volume after this time; a change while it plays counts from its next play" })
        .field("loop", &AudioSource::loop)
        .field("playOnBegin", &AudioSource::playOnBegin, { .tooltip = "Starts playing when the world begins playing, or when it is added to a playing world" })
        .field("spatial", &AudioSource::spatial, { .tooltip = "Heard from the entity's position; otherwise the same everywhere" })
        .field("minDistance", &AudioSource::minDistance, { .min = 0.0, .step = 0.1, .unit = "m", .tooltip = "Full volume up to this distance" })
        .field("maxDistance", &AudioSource::maxDistance, { .min = 0.0, .step = 1.0, .unit = "m", .tooltip = "The sound gets no quieter beyond this distance" });
    return builder->status();
}
}
