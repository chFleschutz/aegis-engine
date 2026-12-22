export module aegis.core:job_system;

import std;

// The job system: a pool of worker threads that runs jobs, closures that produce CPU data (an import's decoded
// images and preprocessed meshes). A job must not call the device, write asset slots or the asset database, or
// record into the profiler: those stay on the main thread (docs/adr/0014-main-thread-owns-the-device.md).
// Whoever submits a job polls its handle at its own safe-point step; there is no main-thread queue.

export namespace aegis::core
{
class JobSystem;

/// @brief The worker threads a JobSystem::Desc asks for by default: one fewer than the hardware threads, as the thread
///        that creates the system runs jobs too (one it waits for that no worker started, parallelFor's calls), and at
///        least one.
[[nodiscard]] auto defaultJobThreads() noexcept -> std::uint32_t;

/// @brief A submitted job, for polling (done) and waiting (JobSystem::wait). A copy names the same job. A default
///        handle, and one from the inline fallback (submit with no JobSystem), is done.
class JobHandle
{
public:
    JobHandle() = default;

    /// @brief Whether the job's function returned, whichever thread ran it. Doesn't block.
    [[nodiscard]] auto done() const -> bool;

private:
    friend class JobSystem;
    struct Job; // An enkiTS task set and its closure, defined in job_system.cpp

    explicit JobHandle(std::shared_ptr<Job> job) :
        m_job{ std::move(job) }
    {
    }

    std::shared_ptr<Job> m_job;
};

/// @brief Runs jobs on a pool of worker threads (an enkiTS task scheduler). The thread that creates it, and the jobs
///        themselves, may submit and wait; no other thread may. The Engine owns one and passes it to the services that
///        use it; code that takes a `JobSystem*` runs its jobs on the calling thread when it is null (the free
///        functions submit, wait and parallelFor).
/// @note Destroying it waits for the jobs that are still running, so it must go before what they read.
class JobSystem
{
public:
    struct Desc
    {
        std::uint32_t threads{ defaultJobThreads() }; // Worker threads, besides the thread that creates it; at least one
        // Workers run below normal OS priority (Linux: below the nice value of the thread that creates it), so a thread
        // with a deadline (the Engine's main thread, which records every frame) gets a core first while jobs run. On
        // Windows a lower priority is strict: jobs then wait while normal threads, of any process, take every core.
        bool lowerPriority{ false };
    };

    JobSystem() :
        JobSystem(Desc{})
    {
    }
    explicit JobSystem(const Desc& desc);
    ~JobSystem();

    // Jobs keep pointers to their scheduler
    JobSystem(const JobSystem&) = delete;
    auto operator=(const JobSystem&) -> JobSystem& = delete;
    JobSystem(JobSystem&&) = delete;
    auto operator=(JobSystem&&) -> JobSystem& = delete;

    /// @brief Runs 'job' on a worker thread. The system keeps the job until it finished, so the handle may be dropped.
    [[nodiscard]] auto submit(std::function<void()> job) -> JobHandle;

    /// @brief Returns once the job of 'handle' finished. A job no worker has started runs on the calling thread; while a
    ///        worker runs it, the calling thread blocks and runs no other job.
    auto wait(const JobHandle& handle) -> void;

    /// @brief Calls 'body' once with every index below 'count', spread over the workers and the calling thread, and
    ///        returns once every call returned. The calls run in no particular order. While it waits, the calling thread
    ///        helps with parallelFor calls only, never a submitted job.
    auto parallelFor(std::uint32_t count, const std::function<void(std::uint32_t)>& body) -> void;

    /// @brief The worker threads, besides the thread that created it.
    [[nodiscard]] auto threads() const noexcept -> std::uint32_t;

    /// @brief The wall time threads have spent in submitted jobs and in parallelFor's calls since the system was
    ///        created, summed over the workers and the threads that waited. A job or range counts once it returned; one
    ///        that a thread runs inside another job is part of that job's time. Any thread may call it.
    [[nodiscard]] auto busyTime() const noexcept -> std::chrono::nanoseconds;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

/// @brief jobs->submit(job), or 'job' run on the calling thread if 'jobs' is null; that handle is done at once.
[[nodiscard]] auto submit(JobSystem* jobs, std::function<void()> job) -> JobHandle;

/// @brief jobs->wait(handle); with no 'jobs', 'handle' is from the inline fallback and done already.
auto wait(JobSystem* jobs, const JobHandle& handle) -> void;

/// @brief jobs->parallelFor(count, body), or every index in order on the calling thread if 'jobs' is null.
auto parallelFor(JobSystem* jobs, std::uint32_t count, const std::function<void(std::uint32_t)>& body) -> void;
}
