module;

#include <cassert>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <sys/resource.h>
#include <unistd.h>
#endif

#include <TaskScheduler.h>

module aegis.core;

import std;

namespace aegis::core
{
struct JobHandle::Job final : enki::ITaskSet
{
    // Whichever thread claims the job first runs its closure: the worker enkiTS hands the task set to, or the thread
    // that waits for it before any worker started it.
    enum class State : std::uint8_t
    {
        Queued,
        Running,
        Done,
    };

    // Low, so a thread that waits for a parallelFor (high) never runs a whole job meanwhile
    explicit Job(std::function<void()> function) :
        m_function{ std::move(function) }
    {
        m_Priority = enki::TASK_PRIORITY_LOW;
    }

    // enkiTS still runs a task set that a waiting thread claimed: it then returns at once.
    auto ExecuteRange(enki::TaskSetPartition /*range*/, std::uint32_t /*threadNum*/) -> void override
    {
        std::ignore = tryRun();
    }

    // Runs the closure if no thread has started it (queued -> running -> done); false if one has.
    [[nodiscard]] auto tryRun() -> bool
    {
        auto expected = State::Queued;
        if (!m_state.compare_exchange_strong(expected, State::Running, std::memory_order_acquire, std::memory_order_relaxed))
            return false;
        // The closure goes once it returned, before the job is done: the system keeps a finished job until a later
        // submit, and a handle keeps it as long as it lives, so what the closure captured (a load's prepared data)
        // must not live with it.
        {
            const auto function = std::exchange(m_function, nullptr);
            function();
        }
        m_state.store(State::Done, std::memory_order_release);
        m_state.notify_all();
        return true;
    }

    [[nodiscard]] auto done() const -> bool
    {
        return m_state.load(std::memory_order_acquire) == State::Done;
    }

    // Blocks until the thread that runs the closure finished it, running nothing meanwhile.
    auto waitDone() const -> void
    {
        for (auto state = m_state.load(std::memory_order_acquire); state != State::Done; state = m_state.load(std::memory_order_acquire))
            m_state.wait(state, std::memory_order_acquire);
    }

    std::function<void()> m_function; // Empty once it ran
    std::atomic<State> m_state{ State::Queued };
};

namespace
{
// One task set of 'count' items, each a call of 'body'; enkiTS splits it into ranges over the threads.
class ParallelFor final : public enki::ITaskSet
{
public:
    ParallelFor(std::uint32_t count, const std::function<void(std::uint32_t)>& body) :
        enki::ITaskSet{ count },
        m_body{ body }
    {
    }

    auto ExecuteRange(enki::TaskSetPartition range, std::uint32_t /*threadNum*/) -> void override
    {
        for (auto i = range.start; i < range.end; ++i)
            m_body(i);
    }

private:
    const std::function<void(std::uint32_t)>& m_body;
};

#ifndef _WIN32
// How far a worker raises its own nice value: Linux's counterpart of Windows' one level below normal.
constexpr int workerNiceIncrement = 5;
#endif

// enkiTS's threadStart, on each worker as it starts: the worker drops below the priority of the thread that created
// the system, so the main thread, which records every frame, gets a core first while jobs keep every other one busy
// (#814). Windows starts a thread at normal priority, which it lowers one level; Linux starts it at its creator's nice
// value, which it raises. Lowering its own priority needs no privileges; a failure leaves it where it was.
auto lowerWorkerPriority(std::uint32_t /*threadNum*/) -> void
{
#ifdef _WIN32
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL))
        log::warn("A job worker keeps its priority: SetThreadPriority failed with error {}", GetLastError());
#else
    // Per thread on Linux: setpriority with a thread ID changes only that thread's nice value
    const auto thread = static_cast<id_t>(gettid());
    errno = 0;
    const int nice = getpriority(PRIO_PROCESS, thread);
    if ((nice == -1 && errno != 0) || setpriority(PRIO_PROCESS, thread, nice + workerNiceIncrement) != 0)
        log::warn("A job worker keeps its priority: {}", std::strerror(errno));
#endif
}
}

struct JobSystem::Impl
{
    enki::TaskScheduler scheduler;
    std::uint32_t threads{ 0 };
    std::mutex mutex;
    // The submitted jobs enkiTS may still run: kept here until enkiTS completed their task sets (also those a waiting
    // thread ran), so a dropped handle frees nothing early.
    std::vector<std::shared_ptr<JobHandle::Job>> jobs;

    // The calling thread may use the scheduler: the one that created it, or one of its workers.
    auto assertMayUse() const -> void
    {
        assert(scheduler.GetThreadNum() != enki::NO_THREAD_NUM && "A JobSystem is used from a thread that is neither its creator nor a job");
    }
};

auto defaultJobThreads() noexcept -> std::uint32_t
{
    return std::max(std::thread::hardware_concurrency(), 2u) - 1;
}

auto JobHandle::done() const -> bool
{
    return !m_job || m_job->done();
}

JobSystem::JobSystem(const Desc& desc) :
    m_impl{ std::make_unique<Impl>() }
{
    m_impl->threads = std::max(desc.threads, 1u);
    enki::TaskSchedulerConfig config;
    config.numTaskThreadsToCreate = m_impl->threads;
    if (desc.lowerPriority)
        config.profilerCallbacks.threadStart = lowerWorkerPriority;
    m_impl->scheduler.Initialize(config);
}

JobSystem::~JobSystem()
{
    m_impl->assertMayUse();
    m_impl->scheduler.WaitforAllAndShutdown();
}

auto JobSystem::submit(std::function<void()> job) -> JobHandle
{
    m_impl->assertMayUse();
    auto submitted = std::make_shared<JobHandle::Job>(std::move(job));
    // enkiTS first, the list second: a task set enkiTS doesn't have yet reads as complete, so a submit on another
    // thread would drop the job from the list while enkiTS still has to run it. 'submitted' keeps it alive in between.
    m_impl->scheduler.AddTaskSetToPipe(submitted.get());
    {
        const std::scoped_lock lock{ m_impl->mutex };
        std::erase_if(m_impl->jobs, [](const auto& kept) { return kept->GetIsComplete(); });
        m_impl->jobs.push_back(submitted);
    }
    return JobHandle{ std::move(submitted) };
}

auto JobSystem::wait(const JobHandle& handle) -> void
{
    m_impl->assertMayUse();
    // Never enkiTS's WaitforTask: it runs other queued tasks of the awaited one's priority meanwhile, so a load that
    // waits for its own import could run another asset's whole import first.
    if (!handle.m_job || handle.m_job->tryRun())
        return;
    handle.m_job->waitDone();
}

auto JobSystem::parallelFor(std::uint32_t count, const std::function<void(std::uint32_t)>& body) -> void
{
    m_impl->assertMayUse();
    if (count == 0)
        return;
    ParallelFor task{ count, body };
    m_impl->scheduler.AddTaskSetToPipe(&task);
    // Helps with parallelFor work only (high), never a submitted job (low)
    m_impl->scheduler.WaitforTask(&task, enki::TASK_PRIORITY_HIGH);
}

auto JobSystem::threads() const noexcept -> std::uint32_t
{
    return m_impl->threads;
}

auto submit(JobSystem* jobs, std::function<void()> job) -> JobHandle
{
    if (jobs)
        return jobs->submit(std::move(job));
    job();
    return {};
}

auto wait(JobSystem* jobs, const JobHandle& handle) -> void
{
    if (jobs)
        jobs->wait(handle);
    else
        assert(handle.done() && "A JobSystem's handle is waited for without it");
}

auto parallelFor(JobSystem* jobs, std::uint32_t count, const std::function<void(std::uint32_t)>& body) -> void
{
    if (jobs)
    {
        jobs->parallelFor(count, body);
        return;
    }
    for (std::uint32_t i = 0; i < count; ++i)
        body(i);
}
}
