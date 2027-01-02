#include <doctest/doctest.h>

import std;
import aegis.reflect;
import aegis.world;

namespace
{
using aegis::Timer;
using aegis::reflect::FieldConversion;
using aegis::reflect::FieldKind;
using aegis::reflect::Value;

constexpr float step{ 1.0f / 60.0f };

// The ticks of 'deltaSeconds' in which 'timer' runs out, counted from 1, of the next 'count'
auto endsIn(Timer& timer, float deltaSeconds, int count) -> std::vector<int>
{
    std::vector<int> ends;
    for (int tick = 1; tick <= count; ++tick)
    {
        if (timer.tick(deltaSeconds))
            ends.push_back(tick);
    }
    return ends;
}
}

TEST_SUITE("world::Timer")
{
    TEST_CASE("runs out once, in the same moment at any tick rate")
    {
        // 1/50 s as a float is a little short, so 100 of them don't quite sum up to 2 s
        for (const int rate : { 30, 50, 60, 144 })
        {
            CAPTURE(rate);
            Timer timer;
            timer.start(2.0f);
            CHECK(endsIn(timer, 1.0f / static_cast<float>(rate), 10 * rate) == std::vector{ 2 * rate });
        }
    }

    TEST_CASE("does not drift over an hour")
    {
        Timer timer;
        timer.start(3600.0f);
        CHECK(endsIn(timer, step, 216'100) == std::vector{ 216'000 });
    }

    TEST_CASE("tells whether it runs, was started and what is left")
    {
        Timer timer;
        CHECK_FALSE(timer.started());
        CHECK_FALSE(timer.running());
        CHECK(timer.left() == 0.0f);
        CHECK_FALSE(timer.tick(1.0f)); // Nothing to run out

        timer.start(2.0f);
        CHECK(timer.started());
        CHECK(timer.running());
        CHECK(timer.left() == 2.0f);
        CHECK_FALSE(timer.tick(0.5f));
        CHECK(timer.left() == 1.5f);

        CHECK(timer.tick(1.5f)); // Exactly at its end
        CHECK(timer.started());
        CHECK_FALSE(timer.running());
        CHECK(timer.left() == 0.0f);
    }

    TEST_CASE("starting it again counts from the new time, whether it runs or is over")
    {
        Timer timer;
        timer.start(2.0f);
        CHECK_FALSE(timer.tick(1.5f));
        timer.start(2.0f);
        CHECK(endsIn(timer, 0.5f, 8) == std::vector{ 4 });
        timer.start(1.0f); // What it overshot doesn't count
        CHECK(timer.left() == 1.0f);
    }

    TEST_CASE("a tick of 0 or less, or of NaN, changes nothing")
    {
        Timer timer;
        for (const float seconds : { 1.0f, 0.0f })
        {
            CAPTURE(seconds);
            timer.start(seconds);
            CHECK_FALSE(timer.tick(0.0f));
            CHECK_FALSE(timer.tick(-1.0f));
            CHECK_FALSE(timer.tick(std::numeric_limits<float>::quiet_NaN()));
            CHECK(timer.running());
            CHECK(timer.left() == seconds);
        }
    }

    TEST_CASE("started with 0, less or what is not finite it runs out in the next tick")
    {
        constexpr float infinity = std::numeric_limits<float>::infinity();
        for (const float seconds : { 0.0f, -1.0f, infinity, -infinity, std::numeric_limits<float>::quiet_NaN() })
        {
            CAPTURE(seconds);
            Timer timer;
            timer.start(seconds);
            CHECK(timer.started());
            CHECK(timer.running());
            CHECK(endsIn(timer, step, 10) == std::vector{ 1 });
        }
    }

    TEST_CASE("stop ends it without a tick that tells, and it can be started again")
    {
        Timer timer;
        timer.stop();
        CHECK_FALSE(timer.started()); // Nothing was there to stop

        timer.start(0.5f);
        timer.stop();
        CHECK(timer.started());
        CHECK_FALSE(timer.running());
        CHECK(timer.left() == 0.0f);
        CHECK(endsIn(timer, step, 60).empty());

        timer.repeat(0.5f); // It overshot by nothing
        CHECK(timer.left() == 0.5f);
        CHECK(endsIn(timer, step, 60) == std::vector{ 30 });
    }

    TEST_CASE("repeat keeps its rate at any tick rate")
    {
        for (const int rate : { 30, 60, 144 })
        {
            CAPTURE(rate);
            Timer timer;
            timer.start(0.1f);
            int ends = 0;
            for (int tick = 0; tick < 10 * rate; ++tick)
            {
                if (timer.tick(1.0f / static_cast<float>(rate)))
                {
                    ++ends;
                    timer.repeat(0.1f);
                }
            }
            CHECK(ends == 100);
        }
    }

    TEST_CASE("repeat counts from the moment it ran out, and carries at most one interval")
    {
        Timer timer;
        timer.start(1.0f);
        CHECK(timer.tick(1.25f));
        timer.repeat(1.0f);
        CHECK(timer.left() == 0.75f);

        // A long frame: once more in the next tick, then its rate again
        CHECK(timer.tick(10.0f));
        timer.repeat(1.0f);
        CHECK(timer.running());
        CHECK_FALSE(timer.tick(0.0f));
        CHECK(timer.tick(0.25f));
        timer.repeat(1.0f);
        CHECK(timer.left() == 0.75f);
    }

    TEST_CASE("repeat with less than a tick runs out once in every tick")
    {
        Timer timer;
        timer.start(0.01f);
        for (int tick = 0; tick < 100; ++tick)
        {
            CHECK(timer.tick(step));
            CHECK_FALSE(timer.running());
            timer.repeat(0.01f);
        }
    }

    TEST_CASE("is a registered field of one number, which keeps it running, over or never started")
    {
        using Conversion = FieldConversion<Timer>;
        static_assert(Conversion::kind == FieldKind::Double);

        Timer running;
        running.start(2.0f);
        CHECK_FALSE(running.tick(step));
        Timer over;
        over.start(0.05f);
        while (!over.tick(0.04f))
        {
        }
        Timer due; // The least that is left
        due.start(0.0f);
        Timer stopped; // The least that is overshot
        stopped.start(1.0f);
        stopped.stop();

        for (Timer timer : { Timer{}, running, over, due, stopped })
        {
            const Value value = Conversion::toValue(timer);
            CAPTURE(std::get<double>(value));
            auto read = Conversion::fromValue(value);
            REQUIRE(read.has_value());
            CHECK(Conversion::toValue(*read) == value);
            CHECK(read->started() == timer.started());
            CHECK(read->running() == timer.running());
            CHECK(endsIn(*read, step, 300) == endsIn(timer, step, 300));
            read->repeat(1.0f);
            timer.repeat(1.0f);
            CHECK(read->left() == timer.left());
        }

        CHECK_FALSE(Conversion::fromValue(Value{ 1.0f }).has_value()); // Another kind
    }
}
