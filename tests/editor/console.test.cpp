#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.editor.core;

namespace
{
using aegis::editor::ConsoleBuffer;
using aegis::editor::ConsoleFilter;
using aegis::log::Level;
}

TEST_SUITE("editor::ConsoleBuffer")
{
    TEST_CASE("keeps messages in the order they arrived")
    {
        ConsoleBuffer console;
        console.push(Level::Info, "first");
        console.push(Level::Warn, "second");

        const auto entries = console.entries();
        REQUIRE(entries.size() == 2);
        CHECK(entries[0].message == "first");
        CHECK(entries[1].level == Level::Warn);
        CHECK(entries[0].sequence < entries[1].sequence);
    }

    TEST_CASE("drops the oldest entries beyond its capacity")
    {
        ConsoleBuffer console{ 3 };
        for (int i = 0; i < 5; ++i)
            console.push(Level::Info, std::to_string(i));

        const auto entries = console.entries();
        REQUIRE(entries.size() == 3);
        CHECK(entries.front().message == "2");
        CHECK(entries.back().message == "4");
        CHECK(console.size() == 3);
    }

    TEST_CASE("filters by level, with fatal counting as error")
    {
        ConsoleBuffer console;
        console.push(Level::Info, "i");
        console.push(Level::Warn, "w");
        console.push(Level::Error, "e");
        console.push(Level::Fatal, "f");

        ConsoleFilter filter;
        filter.info = false;
        CHECK(console.entries(filter).size() == 3);
        filter.warn = false;
        CHECK(console.entries(filter).size() == 2);
        filter.error = false;
        CHECK(console.entries(filter).empty());
    }

    TEST_CASE("searches the message ignoring case")
    {
        ConsoleBuffer console;
        console.push(Level::Info, "Missing asset 1f6b");
        console.push(Level::Info, "Loaded scene");

        ConsoleFilter filter;
        filter.search = "ASSET";
        const auto entries = console.entries(filter);
        REQUIRE(entries.size() == 1);
        CHECK(entries[0].message == "Missing asset 1f6b");

        filter.search = "nothing like it";
        CHECK(console.entries(filter).empty());
    }

    TEST_CASE("clear removes the entries and the last problem")
    {
        ConsoleBuffer console;
        console.push(Level::Warn, "careful");
        REQUIRE(console.lastProblem());

        console.clear();
        CHECK(console.size() == 0);
        CHECK_FALSE(console.lastProblem());
    }

    TEST_CASE("remembers the last warning or error after the buffer dropped it")
    {
        ConsoleBuffer console{ 2 };
        console.push(Level::Info, "before");
        CHECK_FALSE(console.lastProblem());

        console.push(Level::Warn, "warned");
        console.push(Level::Info, "after");
        console.push(Level::Info, "and after");

        const auto problem = console.lastProblem();
        REQUIRE(problem);
        CHECK(problem->message == "warned");

        console.push(Level::Error, "failed");
        CHECK(console.lastProblem()->message == "failed");
    }

    TEST_CASE("formats the filtered lines for copying")
    {
        ConsoleBuffer console;
        console.push(Level::Info, "hello");
        console.push(Level::Warn, "careful");

        ConsoleFilter filter;
        filter.info = false;
        CHECK(console.text(filter) == "[warn] careful\n");
        CHECK(console.text() == "[info] hello\n[warn] careful\n");
    }

    TEST_CASE("formats one line for copying, with its repeats")
    {
        CHECK(aegis::editor::lineText({ .level = Level::Error, .message = "failed" }) == "[error] failed");
        CHECK(aegis::editor::lineText({ .level = Level::Warn, .message = "slow", .repeats = 3 }) == "[warn] slow (×3)");
    }

    TEST_CASE("copies a message with line breaks whole")
    {
        CHECK(aegis::editor::lineText({ .level = Level::Warn, .message = "first\nsecond" }) == "[warn] first\nsecond");

        ConsoleBuffer console;
        console.push(Level::Info, "first\nsecond");
        CHECK(console.text() == "[info] first\nsecond\n");
    }

    TEST_CASE("the first line of a message without a line break is the message")
    {
        const auto line = aegis::editor::firstLine("one line");
        CHECK(line.text == "one line");
        CHECK(line.more == 0);
    }

    TEST_CASE("the first line ends at the first line break and counts the lines after it")
    {
        const auto two = aegis::editor::firstLine("first\nsecond");
        CHECK(two.text == "first");
        CHECK(two.more == 1);

        const auto four = aegis::editor::firstLine("first\nsecond\n\nfourth");
        CHECK(four.text == "first");
        CHECK(four.more == 3);
    }

    TEST_CASE("the first line drops the carriage return of a CRLF break")
    {
        const auto line = aegis::editor::firstLine("first\r\nsecond\r\nthird");
        CHECK(line.text == "first");
        CHECK(line.more == 2);
    }

    TEST_CASE("a trailing line break counts no empty line")
    {
        const auto one = aegis::editor::firstLine("only\n");
        CHECK(one.text == "only");
        CHECK(one.more == 0);

        const auto two = aegis::editor::firstLine("first\r\nsecond\r\n");
        CHECK(two.text == "first");
        CHECK(two.more == 1);

        const auto empty = aegis::editor::firstLine("first\n\n");
        CHECK(empty.text == "first");
        CHECK(empty.more == 1);
    }

    TEST_CASE("the first line of an empty message is empty")
    {
        const auto empty = aegis::editor::firstLine("");
        CHECK(empty.text.empty());
        CHECK(empty.more == 0);

        const auto lineBreak = aegis::editor::firstLine("\n");
        CHECK(lineBreak.text.empty());
        CHECK(lineBreak.more == 0);
    }

    TEST_CASE("search and collapse compare the whole message")
    {
        ConsoleBuffer console;
        console.push(Level::Warn, "first\nsecond 1");
        console.push(Level::Warn, "first\nsecond 2");
        console.push(Level::Warn, "first\nother");

        ConsoleFilter filter;
        filter.search = "SECOND";
        CHECK(console.entries(filter).size() == 2);

        ConsoleFilter collapse;
        collapse.collapse = true;
        const auto entries = console.entries(collapse);
        REQUIRE(entries.size() == 2);
        CHECK(entries[0].repeats == 2);
        CHECK(entries[1].message == "first\nother");
    }

    TEST_CASE("counts the messages of each level, with fatal counting as error")
    {
        ConsoleBuffer console;
        console.push(Level::Info, "i");
        console.push(Level::Warn, "w1");
        console.push(Level::Warn, "w2");
        console.push(Level::Error, "e");
        console.push(Level::Fatal, "f");

        const auto counts = console.counts();
        CHECK(counts.info == 1);
        CHECK(counts.warnings == 2);
        CHECK(counts.errors == 2);
    }

    TEST_CASE("keeps counting the messages the buffer dropped")
    {
        ConsoleBuffer console{ 2 };
        for (int i = 0; i < 5; ++i)
            console.push(Level::Warn, std::to_string(i));

        CHECK(console.size() == 2);
        CHECK(console.counts().warnings == 5);
    }

    TEST_CASE("clear resets the counts")
    {
        ConsoleBuffer console;
        console.push(Level::Info, "i");
        console.push(Level::Warn, "w");
        console.push(Level::Error, "e");

        console.clear();
        const auto counts = console.counts();
        CHECK(counts.info == 0);
        CHECK(counts.warnings == 0);
        CHECK(counts.errors == 0);

        console.push(Level::Warn, "again");
        CHECK(console.counts().warnings == 1);
    }

    TEST_CASE("collapse merges consecutive repeats into the first")
    {
        ConsoleBuffer console;
        console.push(Level::Warn, "careful");
        console.push(Level::Warn, "careful");
        console.push(Level::Warn, "careful");
        console.push(Level::Info, "done");

        ConsoleFilter filter;
        filter.collapse = true;
        const auto entries = console.entries(filter);
        REQUIRE(entries.size() == 2);
        CHECK(entries[0].message == "careful");
        CHECK(entries[0].repeats == 3);
        CHECK(entries[0].sequence == 0);
        CHECK(entries[1].repeats == 1);

        CHECK(console.entries().size() == 4); // Off by default
    }

    TEST_CASE("collapse merges messages that differ only in their numbers")
    {
        ConsoleBuffer console;
        console.push(Level::Warn, "Material 3 has no name; its key is 'material_3'");
        console.push(Level::Warn, "Material 12 has no name; its key is 'material_12'");
        console.push(Level::Warn, "Mesh 4 has no name; its key is 'mesh_4'");

        ConsoleFilter filter;
        filter.collapse = true;
        const auto entries = console.entries(filter);
        REQUIRE(entries.size() == 2);
        CHECK(entries[0].message == "Material 3 has no name; its key is 'material_3'");
        CHECK(entries[0].repeats == 2);
        CHECK(entries[1].repeats == 1);
    }

    TEST_CASE("collapse keeps repeats apart when another message or level comes between")
    {
        ConsoleBuffer console;
        console.push(Level::Warn, "careful");
        console.push(Level::Info, "careful");
        console.push(Level::Warn, "careful");
        console.push(Level::Error, "failed");
        console.push(Level::Warn, "careful");
        console.push(Level::Warn, "careful 2");

        ConsoleFilter filter;
        filter.collapse = true;
        const auto entries = console.entries(filter);
        REQUIRE(entries.size() == 6);
        for (const auto& entry : entries)
            CHECK(entry.repeats == 1);
    }

    TEST_CASE("collapse merges the repeats the filter brings together")
    {
        ConsoleBuffer console;
        console.push(Level::Warn, "careful");
        console.push(Level::Info, "between");
        console.push(Level::Warn, "careful");

        ConsoleFilter filter;
        filter.collapse = true;
        filter.info = false;
        const auto entries = console.entries(filter);
        REQUIRE(entries.size() == 1);
        CHECK(entries[0].repeats == 2);
        CHECK(console.text(filter) == "[warn] careful (×"
                                      "2)\n");
    }

    TEST_CASE("receives messages from the log through a sink")
    {
        ConsoleBuffer console;
        const auto sink = aegis::log::addSink([&console](const aegis::log::Message& message) { console.push(message); });
        aegis::log::setSink([](const aegis::log::Message&) {}); // Keep the test output clean
        aegis::log::warn("value {}", 7);
        aegis::log::setSink({});
        aegis::log::removeSink(sink);

        const auto entries = console.entries();
        REQUIRE(entries.size() == 1);
        CHECK(entries[0].level == Level::Warn);
        CHECK(entries[0].message == "value 7");
    }

    TEST_CASE("keeps the subject of each message")
    {
        ConsoleBuffer console;
        console.push(Level::Info, "plain");
        console.push(Level::Warn, "StaticMesh 0 has no name", aegis::log::Subject::asset(42));

        const auto entries = console.entries();
        REQUIRE(entries.size() == 2);
        CHECK_FALSE(entries[0].subject);
        CHECK(entries[1].subject == aegis::log::Subject::asset(42));
        REQUIRE(console.lastProblem());
        CHECK(console.lastProblem()->subject == aegis::log::Subject::asset(42));
    }

    TEST_CASE("collapse keeps messages about different subjects apart")
    {
        ConsoleBuffer console;
        console.push(Level::Error, "script failed", aegis::log::Subject::entity(1));
        console.push(Level::Error, "script failed", aegis::log::Subject::entity(1));
        console.push(Level::Error, "script failed", aegis::log::Subject::entity(2));
        console.push(Level::Error, "script failed");

        ConsoleFilter filter;
        filter.collapse = true;
        const auto entries = console.entries(filter);
        REQUIRE(entries.size() == 3);
        CHECK(entries[0].repeats == 2);
        CHECK(entries[0].subject == aegis::log::Subject::entity(1));
        CHECK(entries[1].subject == aegis::log::Subject::entity(2));
        CHECK_FALSE(entries[2].subject);
    }

    TEST_CASE("receives the subject of a log scope through a sink")
    {
        ConsoleBuffer console;
        const auto sink = aegis::log::addSink([&console](const aegis::log::Message& message) { console.push(message); });
        aegis::log::setSink([](const aegis::log::Message&) {}); // Keep the test output clean
        {
            const aegis::log::SubjectScope scope{ aegis::log::Subject::file("models/helmet.gltf") };
            aegis::log::warn("no name");
        }
        aegis::log::setSink({});
        aegis::log::removeSink(sink);

        const auto entries = console.entries();
        REQUIRE(entries.size() == 1);
        CHECK(entries[0].subject == aegis::log::Subject::file("models/helmet.gltf"));
    }

    TEST_CASE("the revision moves on a push and a clear, not on a read")
    {
        ConsoleBuffer console{ 2 };
        const auto empty = console.revision();
        console.push(Level::Info, "first");
        const auto pushed = console.revision();
        CHECK(pushed != empty);

        std::ignore = console.entries();
        std::ignore = console.text();
        CHECK(console.revision() == pushed);

        console.push(Level::Info, "second");
        console.push(Level::Info, "third"); // Drops the first: the size stays, the revision moves
        const auto full = console.revision();
        CHECK(full != pushed);

        console.clear();
        CHECK(console.revision() != full);
    }
}

TEST_SUITE("editor::ConsoleFilter")
{
    TEST_CASE("filters are equal when every setting is")
    {
        ConsoleFilter filter;
        CHECK(filter == ConsoleFilter{});
        filter.search = "x";
        CHECK(filter != ConsoleFilter{});
        filter = {};
        filter.collapse = true;
        CHECK(filter != ConsoleFilter{});
    }
}
