#include <doctest/doctest.h>

import std;
import aegis.core;

namespace
{
struct Entry
{
    aegis::log::Level level;
    std::string message;
    aegis::log::Subject subject{};
};

// Captures log output for the scope and restores stderr afterwards.
class Capture
{
public:
    Capture()
    {
        aegis::log::setSink([this](const aegis::log::Message& message) {
            entries.push_back({ message.level, std::string{ message.text }, message.subject });
        });
    }
    ~Capture() { aegis::log::setSink({}); }

    std::vector<Entry> entries;
};
}

TEST_SUITE("core::log")
{
    TEST_CASE("forwards formatted messages with their level to the sink")
    {
        Capture capture;
        aegis::log::info("loaded {} of {}", 3, 5);
        aegis::log::warn("slow frame");
        aegis::log::error("code {}", 7);
        aegis::log::fatal("{}", "boom");

        REQUIRE(capture.entries.size() == 4);
        CHECK(capture.entries[0].level == aegis::log::Level::Info);
        CHECK(capture.entries[0].message == "loaded 3 of 5");
        CHECK(capture.entries[1].level == aegis::log::Level::Warn);
        CHECK(capture.entries[1].message == "slow frame");
        CHECK(capture.entries[2].level == aegis::log::Level::Error);
        CHECK(capture.entries[2].message == "code 7");
        CHECK(capture.entries[3].level == aegis::log::Level::Fatal);
        CHECK(capture.entries[3].message == "boom");
    }

    TEST_CASE("an empty sink removes the previous one")
    {
        std::size_t calls = 0;
        aegis::log::setSink([&](const aegis::log::Message&) { ++calls; });
        aegis::log::info("captured");
        aegis::log::setSink({});
        aegis::log::info("to stderr");
        CHECK(calls == 1);
    }

    TEST_CASE("an added sink receives messages next to the primary output")
    {
        Capture primary;
        std::vector<Entry> added;
        const auto id = aegis::log::addSink([&](const aegis::log::Message& message) {
            added.push_back({ message.level, std::string{ message.text }, message.subject });
        });
        aegis::log::warn("slow frame {}", 12);
        aegis::log::removeSink(id);

        REQUIRE(added.size() == 1);
        CHECK(added[0].level == aegis::log::Level::Warn);
        CHECK(added[0].message == "slow frame 12");
        REQUIRE(primary.entries.size() == 1);
        CHECK(primary.entries[0].message == "slow frame 12");
    }

    TEST_CASE("an added sink outlives replacing the primary output")
    {
        std::size_t calls = 0;
        const auto id = aegis::log::addSink([&](const aegis::log::Message&) { ++calls; });
        {
            Capture capture;
            aegis::log::info("captured");
        }
        aegis::log::info("to stderr");
        aegis::log::removeSink(id);
        CHECK(calls == 2);
    }

    TEST_CASE("a removed sink receives no further messages")
    {
        Capture capture;
        std::size_t firstCalls = 0;
        std::size_t secondCalls = 0;
        const auto first = aegis::log::addSink([&](const aegis::log::Message&) { ++firstCalls; });
        const auto second = aegis::log::addSink([&](const aegis::log::Message&) { ++secondCalls; });
        CHECK(first != second);

        aegis::log::info("both");
        aegis::log::removeSink(first);
        aegis::log::info("second only");
        aegis::log::removeSink(second);
        aegis::log::info("neither");

        CHECK(firstCalls == 1);
        CHECK(secondCalls == 2);
        CHECK(capture.entries.size() == 3);
    }

    TEST_CASE("removing an unknown sink is ignored")
    {
        Capture capture;
        std::size_t calls = 0;
        const auto id = aegis::log::addSink([&](const aegis::log::Message&) { ++calls; });
        aegis::log::removeSink(id);
        aegis::log::removeSink(id);
        aegis::log::info("after");
        CHECK(calls == 0);
        CHECK(capture.entries.size() == 1);
    }

    TEST_CASE("a message outside every scope has no subject")
    {
        Capture capture;
        aegis::log::info("plain");
        REQUIRE(capture.entries.size() == 1);
        CHECK_FALSE(capture.entries[0].subject);
        CHECK_FALSE(aegis::log::currentSubject());
    }

    TEST_CASE("a scope's subject reaches every sink")
    {
        Capture primary;
        std::vector<Entry> added;
        const auto id = aegis::log::addSink([&](const aegis::log::Message& message) {
            added.push_back({ message.level, std::string{ message.text }, message.subject });
        });
        {
            const aegis::log::SubjectScope scope{ aegis::log::Subject::asset(42) };
            aegis::log::warn("no name");
        }
        aegis::log::warn("after");
        aegis::log::removeSink(id);

        REQUIRE(primary.entries.size() == 2);
        CHECK(primary.entries[0].subject == aegis::log::Subject::asset(42));
        CHECK_FALSE(primary.entries[1].subject);
        REQUIRE(added.size() == 2);
        CHECK(added[0].subject == aegis::log::Subject::asset(42));
        CHECK_FALSE(added[1].subject);
    }

    TEST_CASE("the innermost scope wins until it ends")
    {
        Capture capture;
        {
            const aegis::log::SubjectScope outer{ aegis::log::Subject::file("models/helmet.gltf") };
            aegis::log::info("outer");
            {
                const aegis::log::SubjectScope inner{ aegis::log::Subject::entity(7) };
                aegis::log::info("inner");
            }
            aegis::log::info("outer again");
        }

        REQUIRE(capture.entries.size() == 3);
        CHECK(capture.entries[0].subject == aegis::log::Subject::file("models/helmet.gltf"));
        CHECK(capture.entries[1].subject == aegis::log::Subject::entity(7));
        CHECK(capture.entries[2].subject == aegis::log::Subject::file("models/helmet.gltf"));
    }

    TEST_CASE("subjects of different kinds or values differ")
    {
        CHECK(aegis::log::Subject::asset(7) != aegis::log::Subject::entity(7));
        CHECK(aegis::log::Subject::asset(7) != aegis::log::Subject::asset(8));
        CHECK(aegis::log::Subject::file("a/b.obj") == aegis::log::Subject::file(std::filesystem::path{ "a" } / "b.obj"));
        CHECK(aegis::log::Subject::file("a/b.obj") != aegis::log::Subject{});
    }

    TEST_CASE("another thread doesn't see a scope")
    {
        Capture capture;
        const aegis::log::SubjectScope scope{ aegis::log::Subject::entity(3) };
        std::jthread{ [] { aegis::log::info("worker"); } }.join();
        aegis::log::info("main");

        REQUIRE(capture.entries.size() == 2);
        CHECK(capture.entries[0].message == "worker");
        CHECK_FALSE(capture.entries[0].subject);
        CHECK(capture.entries[1].subject == aegis::log::Subject::entity(3));
    }

    TEST_CASE("names every level")
    {
        CHECK(aegis::log::levelName(aegis::log::Level::Info) == "info");
        CHECK(aegis::log::levelName(aegis::log::Level::Warn) == "warn");
        CHECK(aegis::log::levelName(aegis::log::Level::Error) == "error");
        CHECK(aegis::log::levelName(aegis::log::Level::Fatal) == "fatal");
    }

    TEST_CASE("logging from several threads loses no message")
    {
        Capture capture;
        {
            std::vector<std::jthread> threads;
            for (int t = 0; t < 4; ++t)
                threads.emplace_back([] {
                    for (int i = 0; i < 100; ++i)
                        aegis::log::info("tick {}", i);
                });
        }
        CHECK(capture.entries.size() == 400);
    }
}
