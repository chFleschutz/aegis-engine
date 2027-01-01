module aegis.world;

import std;
import aegis.core;

namespace aegis::world
{
void World::setMainCamera(Entity camera)
{
    std::vector<Entity> previous;
    for (const auto entity : m_registry.view<MainCamera>())
    {
        if (Entity{ entity } != camera)
            previous.push_back(Entity{ entity });
    }
    for (const auto entity : previous)
        m_registry.remove<MainCamera>(entity);
    if (m_registry.valid(camera) && !m_registry.has<MainCamera>(camera))
        m_registry.add<MainCamera>(camera);
}

void World::setTimeScale(float scale)
{
    if (!(scale >= 0.0f))
    {
        log::warn("World::setTimeScale: {} is not a scale of 0 or more, using 0", scale);
        scale = 0.0f;
    }
    m_timeScale = scale;
}

void World::snapshotSystems()
{
    for (auto& attached : m_systems)
        attached.system->onSnapshot(m_registry);
}

void World::restoreTime(const Time& time, double stepRemainder)
{
    setTimeScale(time.timeScale);
    m_fixedStep.setRemainder(stepRemainder);
    auto& restored = m_registry.m_time;
    restored = Time{
        .timeScale = m_timeScale,
        .fixedStepSeconds = m_fixedStep.step(),
        .alpha = m_fixedStep.alpha(),
        .elapsedSeconds = time.elapsedSeconds,
        .frame = time.frame,
        .steps = time.steps,
        .beganIn = restored.beganIn,
    };
}

void World::begin(UpdateMode mode)
{
    m_registry.m_time.mode = mode;
    m_played = m_played || mode == UpdateMode::Play;
    m_eventsReachSteps = canStep(mode);
    m_registry.m_time.beganIn = m_played ? UpdateMode::Play : UpdateMode::Edit;
    for (auto& attached : m_systems)
    {
        if (runs(*attached.system, mode))
        {
            attached.system->onBegin(m_registry);
            attached.system->m_begun = true;
        }
    }
    m_begun = true;
    m_begunInPlay = m_begunInPlay || mode == UpdateMode::Play;
}

void World::update(float deltaSeconds, UpdateMode mode)
{
    aegis::ScopeProfiler profiler("Scene Update");

    m_registry.m_events.swap(m_eventsReachSteps);
    applyDeferred();

    const float scaledSeconds = deltaSeconds * m_timeScale;
    auto& time = m_registry.m_time;
    time.deltaSeconds = scaledSeconds;
    time.unscaledDeltaSeconds = deltaSeconds;
    time.timeScale = m_timeScale;
    time.elapsedSeconds += scaledSeconds;
    ++time.frame;
    time.fixedStepSeconds = m_fixedStep.step();
    time.mode = mode;
    m_eventsReachSteps = canStep(mode);
    const auto steps = m_eventsReachSteps ? m_fixedStep.advance(scaledSeconds) : 0;
    time.alpha = m_fixedStep.alpha();

    for (const auto phase : { Phase::PreUpdate, Phase::FixedUpdate, Phase::Update, Phase::PostUpdate, Phase::LateUpdate })
    {
        if (phase == Phase::FixedUpdate)
        {
            for (std::uint32_t step = 0; step < steps; ++step)
            {
                ++time.steps;
                m_registry.m_events.beginStep();
                for (auto& attached : m_systems)
                {
                    if (runs(*attached.system, mode))
                        attached.system->onFixedUpdate(m_registry, time.fixedStepSeconds);
                }
                m_registry.m_events.endStep();
            }
        }
        for (auto& attached : m_systems)
        {
            if (attached.system->phase() == phase && runs(*attached.system, mode))
                attached.system->onUpdate(m_registry, scaledSeconds);
        }
    }
}

void World::reset()
{
    for (auto& attached : m_systems)
        attached.system->onDetach(m_registry);
    m_deferred.clear();
    m_registry.m_events.clear();
    m_registry.clear();
    // After the clear, so a script's onDestroy or a later system's onDetach still finds an earlier system
    for (auto& attached : m_systems)
        attached.eraseContext(m_registry);
    m_systems.clear();
    m_timeScale = 1.0f; // A reset world (a scene reload, quitting to a menu) must not stay paused
    m_eventsReachSteps = true;
    m_begun = false;
    m_begunInPlay = false;
}

void World::applyDeferred()
{
    // A command may defer more; those wait for the next update
    auto commands = std::move(m_deferred);
    m_deferred.clear();
    for (auto& command : commands)
        command(m_registry);
}
}
