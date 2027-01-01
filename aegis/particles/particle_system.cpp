module aegis.particles;

import std;
import aegis.assets.data;
import aegis.world;

namespace aegis::particles
{
auto poseOf(const GlobalTransform& transform) -> EmitterPose
{
    return { .location = transform.location(), .rotation = transform.rotation() };
}

namespace
{
// Whether the emitter's entity goes: it has destroyWhenDone and is done, with no burst due and not waiting for play
auto endsEntity(const ParticleEmitter& emitter, const EmitterState& state) -> bool
{
    return emitter.destroyWhenDone && !state.waiting && state.burstDue == 0 && state.simulation.done();
}
}

void ParticleSystem::onAttach(world::Registry& registry)
{
    registry.onDestroy<ParticleEmitter>().connect<&ParticleSystem::onEmitterDestroyed>(this);
}

void ParticleSystem::onDetach(world::Registry& registry)
{
    registry.onDestroy<ParticleEmitter>().disconnect(this);
}

void ParticleSystem::onUpdate(world::Registry& registry, float deltaSeconds)
{
    const auto& time = registry.time();
    const bool editing = time.mode == world::UpdateMode::Edit;
    if (editing && time.beganIn == world::UpdateMode::Play)
        return; // A paused play

    std::vector<world::Entity> done;
    for (auto&& [id, transform, emitter] : registry.view<GlobalTransform, ParticleEmitter>().each())
    {
        const world::Entity entity{ id };
        auto& state = *findState(registry, entity);
        if (editing)
            preview(emitter, state);

        // A failed texture doesn't hold the emitter, which may have to end (destroyWhenDone), nor does a reference without
        // a slot, which no load fills
        const bool pending = emitter.texture.slot() && emitter.texture.state() == assets::AssetState::Pending;
        if (!pending && deltaSeconds > 0.0f)
        {
            const auto pose = poseOf(transform);
            state.simulation.step(emitter, pose, deltaSeconds);
            // After the step: a particle that lives shorter than it still shows, and those that ended in it left their room
            state.simulation.burst(emitter, pose, std::exchange(state.burstDue, 0u));
        }

        if (!editing && endsEntity(emitter, state))
            done.push_back(entity);
    }

    auto* owner = registry.context<world::World>();
    if (!owner)
        return;
    for (const auto entity : done)
    {
        owner->defer([entity](world::Registry& deferred) {
            // Unless it was started again, or edited, since the update that found it done
            if (deferred.valid(entity) && deferred.has<ParticleEmitter>(entity) && deferred.has<EmitterState>(entity) &&
                endsEntity(deferred.get<ParticleEmitter>(entity), deferred.get<EmitterState>(entity)))
                deferred.destroy(entity);
        });
    }
}

auto ParticleSystem::findState(world::Registry& registry, world::Entity entity) -> EmitterState*
{
    if (!registry.valid(entity) || !registry.has<ParticleEmitter>(entity))
        return nullptr;
    if (registry.has<EmitterState>(entity))
        return &registry.get<EmitterState>(entity);

    const auto& emitter = registry.get<ParticleEmitter>(entity);
    EmitterState state{ .simulation = makeSimulation(emitter), .waiting = !emitter.playOnBegin };
    if (state.waiting)
        state.simulation.stop();
    return &registry.add<EmitterState>(entity, std::move(state));
}

auto ParticleSystem::findStateOrWarn(Entity entity, std::string_view call) -> EmitterState*
{
    if (entity && !entity.registry().context<ParticleSystem>())
    {
        world::warnOnce(entity.registry(), {}, "This world has no particles: it has no ParticleSystem");
        return nullptr;
    }
    if (!entity.has<ParticleEmitter>())
    {
        entity.warnOnce(std::format("Cannot {} the particles: {}", call, entity ? "it has no ParticleEmitter" : "the entity is null or gone"));
        return nullptr;
    }
    return entity.registry().context<ParticleSystem>()->findState(entity.registry(), entity);
}

auto ParticleSystem::makeSimulation(const ParticleEmitter& emitter) -> Simulation
{
    return Simulation{ emitter.seed != 0 ? emitter.seed : ++m_lastSeed };
}

void ParticleSystem::preview(const ParticleEmitter& emitter, EmitterState& state)
{
    const bool changed = state.edited && *state.edited != emitter;
    if (changed && state.edited->seed != emitter.seed)
        state.simulation = makeSimulation(emitter);
    else if (changed || state.simulation.done())
        state.simulation.restart();
    if (changed || !state.edited)
        state.edited = emitter;
}

void ParticleSystem::onEmitterDestroyed(entt::registry& registry, entt::entity entity)
{
    // Already gone if the entity is being destroyed and its EmitterState went first
    registry.remove<EmitterState>(entity);
}

auto play(Entity entity) -> bool
{
    auto* state = ParticleSystem::findStateOrWarn(entity, "play");
    if (!state)
        return false;
    state->simulation.restart();
    state->burstDue = 0;
    state->waiting = false;
    return true;
}

auto stop(Entity entity) -> bool
{
    auto* state = ParticleSystem::findStateOrWarn(entity, "stop");
    if (!state)
        return false;
    state->simulation.stop();
    state->waiting = false;
    return true;
}

auto burst(Entity entity, std::uint32_t count) -> bool
{
    auto* state = ParticleSystem::findStateOrWarn(entity, "burst");
    if (!state)
        return false;
    if (count == 0)
        return true; // An emitter that waits for play goes on waiting
    state->burstDue += std::min(count, std::numeric_limits<std::uint32_t>::max() - state->burstDue);
    state->waiting = false;
    return true;
}

auto isAlive(Entity entity) -> bool
{
    if (!entity.has<ParticleEmitter>() || !entity.registry().context<ParticleSystem>())
        return false;
    if (!entity.has<EmitterState>())
        return entity.get<ParticleEmitter>().playOnBegin;
    const auto& state = entity.get<EmitterState>();
    return state.burstDue > 0 || !state.simulation.done();
}
}
