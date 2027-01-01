module aegis.animation;

import std;
import aegis.assets.data;
import aegis.world;
import :animation_system_impl;

namespace aegis::animation
{
void emitMarkers(world::Registry& registry, world::Entity entity, const assets::AssetRef<assets::AnimationClip>& clip, const PlayerStep& step)
{
    const auto loaded = clip.shared();
    if (!loaded || loaded->markers.empty())
        return;

    const auto emitWhere = [&](const auto& passed) {
        const auto emit = [&](const assets::ClipMarker& marker) {
            if (passed(marker.time))
                registry.events().emit(ClipMarkerReached{ .entity = entity, .clip = clip, .marker = marker.name });
        };
        if (step.forwards)
            std::ranges::for_each(loaded->markers, emit);
        else
            std::ranges::for_each(loaded->markers | std::views::reverse, emit);
    };
    // The step's stretch, as ClipStep describes it: what lies after its start and what lies up to its end
    const auto afterFrom = [&](float time) { return step.forwards ? time > step.clip.from : time < step.clip.from; };
    const auto upToTime = [&](float time) { return step.forwards ? time <= step.clip.time : time >= step.clip.time; };

    // A looping step as long as the clip comes past the start on its own
    const float start = step.forwards ? 0.0f : loaded->duration;
    if (step.starts && !(step.clip.wrapped && upToTime(start)))
        emitWhere([&](float time) { return time == start; });
    if (step.clip.wrapped)
    {
        emitWhere(afterFrom);
        emitWhere(upToTime);
    }
    else
        emitWhere([&](float time) { return afterFrom(time) && upToTime(time); });
}
}
