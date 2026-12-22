#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

#include <doctest/doctest.h>

import std;
import aegis.core;

using aegis::core::JobHandle;
using aegis::core::JobSystem;

namespace
{
// The calling thread's OS priority, larger meaning it gets a core first: Windows' priority level, Linux's nice negated
auto threadPriority() -> int
{
#ifdef _WIN32
    return GetThreadPriority(GetCurrentThread());
#else
    return -getpriority(PRIO_PROCESS, static_cast<id_t>(gettid()));
#endif
}

// The priority of the worker that runs a job of 'jobs', polled for, never waited for: a wait could run it on this thread.
// Polls with a sleep and gives up after 30 s: on Windows a lowered worker gets no core while normal threads take them all.
auto priorityOfAJob(JobSystem& jobs) -> int
{
    std::atomic<int> priority{ 0 };
    std::atomic<std::thread::id> runner;
    const auto handle = jobs.submit([&] {
        priority = threadPriority();
        runner = std::this_thread::get_id();
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 30 };
    while (!handle.done() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    REQUIRE_MESSAGE(handle.done(), "no worker ran the job within 30 s");
    REQUIRE(runner.load() != std::this_thread::get_id());
    return priority.load();
}
}

TEST_SUITE("core::JobSystem")
{
    TEST_CASE("defaults to one worker fewer than the hardware threads, at least one")
    {
        const auto threads = aegis::core::defaultJobThreads();
        CHECK(threads >= 1);
        CHECK(threads == std::max(std::thread::hardware_concurrency(), 2u) - 1);
        CHECK(JobSystem::Desc{}.threads == threads);
    }

    TEST_CASE("starts at least one worker")
    {
        const JobSystem jobs{ { .threads = 0 } };
        CHECK(jobs.threads() == 1);
    }

    TEST_CASE("a submitted job runs on a worker and its handle reports done")
    {
        JobSystem jobs{ { .threads = 2 } };
        std::atomic<bool> release{ false };
        std::atomic<bool> ran{ false };
        std::thread::id runner;
        const auto handle = jobs.submit([&] {
            while (!release.load())
                std::this_thread::yield();
            runner = std::this_thread::get_id();
            ran = true;
        });
        // The job spins until released, so it cannot be done before
        CHECK_FALSE(handle.done());
        release = true;
        jobs.wait(handle);
        CHECK(handle.done());
        CHECK(ran.load());
        CHECK(runner != std::thread::id{});
    }

    TEST_CASE("a job of a system that lowers its priority runs below the thread that created it, which keeps its own")
    {
        const auto creator = threadPriority();
        JobSystem jobs{ { .threads = 2, .lowerPriority = true } };
        const auto worker = priorityOfAJob(jobs);
        CHECK(worker < creator);
        CHECK(threadPriority() == creator);
    }

    TEST_CASE("a job of a system that keeps its priority runs at the priority of the thread that created it")
    {
        // Windows starts a thread at normal priority, the test's own
        const auto creator = threadPriority();
        JobSystem jobs{ { .threads = 2 } };
        CHECK(priorityOfAJob(jobs) == creator);
    }

    TEST_CASE("done becomes true without a wait")
    {
        JobSystem jobs{ { .threads = 1 } };
        std::atomic<int> value{ 0 };
        const auto handle = jobs.submit([&] { value = 42; });
        while (!handle.done())
            std::this_thread::yield();
        CHECK(value.load() == 42);
    }

    TEST_CASE("a default handle is done")
    {
        const JobHandle handle;
        CHECK(handle.done());
    }

    TEST_CASE("a wait on a job no worker started runs only that job, on the waiting thread")
    {
        // One worker, held until the end, so the queued jobs run only where a wait runs them
        JobSystem jobs{ { .threads = 1 } };
        std::atomic<bool> started{ false };
        std::atomic<bool> release{ false };
        const auto blocker = jobs.submit([&] {
            started = true;
            while (!release.load())
                std::this_thread::yield();
        });
        while (!started.load())
            std::this_thread::yield();

        std::thread::id runner;
        const auto handle = jobs.submit([&] { runner = std::this_thread::get_id(); });
        // Queued after the awaited job: enkiTS's own WaitforTask would run these first (the queue's front)
        std::vector<JobHandle> others;
        for (int i = 0; i < 4; ++i)
            others.push_back(jobs.submit([] {}));

        jobs.wait(handle);
        CHECK(handle.done());
        CHECK(runner == std::this_thread::get_id());
        CHECK(std::ranges::none_of(others, [](const JobHandle& other) { return other.done(); }));

        release = true;
        for (const auto& other : others)
            jobs.wait(other);
        jobs.wait(blocker);
        CHECK(blocker.done());
    }

    TEST_CASE("a job the waiting thread ran runs once, though its worker still gets it")
    {
        std::atomic<int> runs{ 0 };
        {
            JobSystem jobs{ { .threads = 1 } };
            std::atomic<bool> started{ false };
            std::atomic<bool> release{ false };
            const auto blocker = jobs.submit([&] {
                started = true;
                while (!release.load())
                    std::this_thread::yield();
            });
            while (!started.load())
                std::this_thread::yield();
            const auto handle = jobs.submit([&] { ++runs; });
            jobs.wait(handle);
            CHECK(runs.load() == 1);
            release = true;
            jobs.wait(blocker);
        } // Destroying the system waits until the worker had the claimed job too
        CHECK(runs.load() == 1);
    }

    TEST_CASE("a wait on a job a worker runs runs no other job meanwhile")
    {
        JobSystem jobs{ { .threads = 1 } };
        std::atomic<bool> started{ false };
        std::atomic<bool> finished{ false };
        const auto running = jobs.submit([&] {
            started = true;
            std::this_thread::sleep_for(std::chrono::milliseconds{ 50 });
            finished = true;
        });
        while (!started.load())
            std::this_thread::yield();

        // The only worker is busy: only the waiting thread could run this one before the awaited job finished
        std::atomic<bool> ranEarly{ false };
        const auto other = jobs.submit([&] { ranEarly = !finished.load(); });

        jobs.wait(running);
        CHECK(running.done());
        jobs.wait(other);
        CHECK_FALSE(ranEarly.load());
    }

    TEST_CASE("a thread that waits for a parallelFor runs no submitted job meanwhile")
    {
        // The only worker takes part of the loop and submits a job while it still runs its part: the calling thread,
        // done with its own calls, waits for the worker's instead of running that job
        JobSystem jobs{ { .threads = 1 } };
        const auto caller = std::this_thread::get_id();
        std::atomic<bool> submitted{ false };
        std::atomic<bool> loopDone{ false };
        std::atomic<bool> ranInLoop{ false };
        JobHandle job;
        jobs.parallelFor(16, [&](std::uint32_t) {
            if (std::this_thread::get_id() == caller)
            {
                // Holds the calling thread's part until the worker took one, however late it is scheduled
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 5 };
                while (!submitted.load() && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::yield();
            }
            else if (!submitted.exchange(true))
            {
                job = jobs.submit([&] { ranInLoop = std::this_thread::get_id() == caller && !loopDone.load(); });
                std::this_thread::sleep_for(std::chrono::milliseconds{ 50 });
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        });
        loopDone = true;
        REQUIRE(submitted.load());
        jobs.wait(job);
        CHECK_FALSE(ranInLoop.load());
    }

    TEST_CASE("a dropped handle's job still runs, and destroying the system waits for it")
    {
        std::atomic<int> ran{ 0 };
        {
            JobSystem jobs{ { .threads = 2 } };
            for (int i = 0; i < 16; ++i)
            {
                (void)jobs.submit([&] {
                    std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
                    ++ran;
                });
            }
        }
        CHECK(ran.load() == 16);
    }

    TEST_CASE("a finished job frees what its closure captured, while its handle and the system still keep the job")
    {
        JobSystem jobs{ { .threads = 1 } };
        auto captured = std::make_shared<int>(7);
        const auto handle = jobs.submit([captured] { (void)*captured; });
        jobs.wait(handle);
        CHECK(handle.done());
        CHECK(captured.use_count() == 1);
    }

    TEST_CASE("parallelFor runs every index exactly once")
    {
        JobSystem jobs{ { .threads = 3 } };
        for (const std::uint32_t count : { 0u, 1u, 7u, 1000u })
        {
            CAPTURE(count);
            std::vector<std::atomic<int>> calls(count);
            jobs.parallelFor(count, [&](std::uint32_t i) { ++calls[i]; });
            CHECK(std::ranges::all_of(calls, [](const auto& c) { return c.load() == 1; }));
        }
    }

    TEST_CASE("parallelFor spreads the indices over several threads")
    {
        JobSystem jobs{ { .threads = 3 } };
        std::mutex mutex;
        std::set<std::thread::id> threads;
        jobs.parallelFor(64, [&](std::uint32_t) {
            std::this_thread::sleep_for(std::chrono::milliseconds{ 2 });
            const std::scoped_lock lock{ mutex };
            threads.insert(std::this_thread::get_id());
        });
        CHECK(threads.size() > 1);
    }

    TEST_CASE("a job may submit and wait for jobs")
    {
        JobSystem jobs{ { .threads = 2 } };
        std::atomic<int> inner{ 0 };
        const auto outer = jobs.submit([&] {
            const auto child = jobs.submit([&] { ++inner; });
            jobs.parallelFor(10, [&](std::uint32_t) { ++inner; });
            jobs.wait(child);
        });
        jobs.wait(outer);
        CHECK(inner.load() == 11);
    }

    TEST_CASE("busyTime counts the time a job ran")
    {
        JobSystem jobs{ { .threads = 1 } };
        CHECK(jobs.busyTime() == std::chrono::nanoseconds{ 0 });
        jobs.wait(jobs.submit([] { std::this_thread::sleep_for(std::chrono::milliseconds{ 50 }); }));
        CHECK(jobs.busyTime() >= std::chrono::milliseconds{ 50 });
    }

    TEST_CASE("busyTime counts the parallelFor ranges a job runs itself as part of the job")
    {
        // Polled, never waited for: a wait could run the job on this thread while the worker takes its range, and both count
        JobSystem jobs{ { .threads = 1 } };
        const auto start = std::chrono::steady_clock::now();
        const auto handle = jobs.submit([&] {
            jobs.parallelFor(1, [](std::uint32_t) { std::this_thread::sleep_for(std::chrono::milliseconds{ 50 }); });
        });
        while (!handle.done())
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        const auto elapsed = std::chrono::steady_clock::now() - start;
        CHECK(jobs.busyTime() >= std::chrono::milliseconds{ 50 });
        // Counted twice it would be about double; an upper bound of its own would fail when a busy machine oversleeps
        CHECK(jobs.busyTime() <= elapsed);
    }

    TEST_CASE("jobs that several threads submit at once each run exactly once")
    {
        // Three jobs and the calling thread submit at the same time. Each waits for its job at once and drops the
        // handle, often before enkiTS is done with the job: only the system's own list keeps it alive then.
        constexpr std::size_t submitters = 4;
        constexpr std::size_t jobsPerSubmitter = 5000;
        std::vector<std::atomic<int>> runs(submitters * jobsPerSubmitter);
        {
            JobSystem jobs{ { .threads = submitters } }; // One worker more than submits, to run jobs meanwhile
            std::latch start{ static_cast<std::ptrdiff_t>(submitters) };
            const auto submitAll = [&](std::size_t submitter) {
                start.arrive_and_wait();
                for (std::size_t i = 0; i < jobsPerSubmitter; ++i)
                    jobs.wait(jobs.submit([&run = runs[submitter * jobsPerSubmitter + i]] { ++run; }));
            };
            std::vector<JobHandle> handles;
            for (std::size_t submitter = 1; submitter < submitters; ++submitter)
                handles.push_back(jobs.submit([&submitAll, submitter] { submitAll(submitter); }));
            submitAll(0);
            for (const auto& handle : handles)
                jobs.wait(handle);
        } // Destroying the system waits until the workers had every job, so a second run would show
        CHECK(std::ranges::all_of(runs, [](const auto& run) { return run.load() == 1; }));
    }

    TEST_CASE("repeated submits, waits and parallelFors stay consistent")
    {
        JobSystem jobs{ { .threads = 4 } };
        for (int round = 0; round < 200; ++round)
        {
            CAPTURE(round);
            std::atomic<std::uint64_t> sum{ 0 };
            std::vector<JobHandle> handles;
            for (std::uint64_t i = 1; i <= 32; ++i)
                handles.push_back(jobs.submit([&sum, i] { sum += i; }));
            jobs.parallelFor(100, [&](std::uint32_t i) { sum += i; });
            for (const auto& handle : handles)
                jobs.wait(handle);
            CHECK(std::ranges::all_of(handles, [](const JobHandle& handle) { return handle.done(); }));
            CHECK(sum.load() == 32 * 33 / 2 + 99 * 100 / 2);
        }
    }
}

TEST_SUITE("core::JobSystem inline fallback")
{
    TEST_CASE("submit without a system runs the job at once and its handle is done")
    {
        const auto caller = std::this_thread::get_id();
        std::thread::id runner;
        const auto handle = aegis::core::submit(nullptr, [&] { runner = std::this_thread::get_id(); });
        CHECK(handle.done());
        CHECK(runner == caller);
        aegis::core::wait(nullptr, handle);
    }

    TEST_CASE("parallelFor without a system runs every index in order on the calling thread")
    {
        const auto caller = std::this_thread::get_id();
        std::vector<std::uint32_t> order;
        bool sameThread{ true };
        aegis::core::parallelFor(nullptr, 5, [&](std::uint32_t i) {
            order.push_back(i);
            sameThread = sameThread && std::this_thread::get_id() == caller;
        });
        CHECK(order == std::vector<std::uint32_t>{ 0, 1, 2, 3, 4 });
        CHECK(sameThread);
    }

    TEST_CASE("the free functions forward to a system")
    {
        JobSystem jobs{ { .threads = 2 } };
        std::atomic<int> count{ 0 };
        const auto handle = aegis::core::submit(&jobs, [&] { ++count; });
        aegis::core::wait(&jobs, handle);
        aegis::core::parallelFor(&jobs, 20, [&](std::uint32_t) { ++count; });
        CHECK(count.load() == 21);
    }
}
