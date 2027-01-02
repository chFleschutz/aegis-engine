#include <doctest/doctest.h>

import std;
import aegis.world;

namespace
{
using aegis::world::Events;
using aegis::world::Phase;
using aegis::world::Registry;
using aegis::world::UpdateMode;
using aegis::world::World;

struct Hit
{
    int damage{ 0 };
};

struct Message
{
    std::string text;
};

// Emits a Hit{ base + update } in every update and records the damages it read, per update. The tag makes distinct
// types, one per system a world holds.
template<int Tag>
struct Pinger : aegis::world::System
{
    Pinger(int base, std::vector<std::vector<int>>& log) :
        m_base(base),
        m_log(log)
    {
    }

    void onUpdate(Registry& registry, float) override
    {
        std::vector<int> seen;
        for (const auto& hit : registry.events().read<Hit>())
            seen.push_back(hit.damage);
        m_log.push_back(std::move(seen));
        registry.events().emit(Hit{ m_base + static_cast<int>(m_log.size()) });
    }

    int m_base;
    std::vector<std::vector<int>>& m_log;
};

// An event that can only be moved
struct Parcel
{
    std::unique_ptr<int> content;
};

// Emits a Hit in each of its first 'emits' updates, damage 0 first, in UpdateMode::Edit too, and records the damages its
// fixed steps and its updates read
struct Counter : aegis::world::System
{
    explicit Counter(int emits) :
        m_emits(emits)
    {
    }

    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }
    void onFixedUpdate(Registry& registry, float) override
    {
        for (const auto& hit : registry.events().readStep<Hit>())
            fixed.push_back(hit.damage);
    }
    void onUpdate(Registry& registry, float) override
    {
        for (const auto& hit : registry.events().read<Hit>())
            updated.push_back(hit.damage);
        if (m_emitted < m_emits)
            registry.events().emit(Hit{ m_emitted++ });
    }

    std::vector<int> fixed;
    std::vector<int> updated;

private:
    int m_emits;
    int m_emitted{ 0 };
};

// What a free function that doesn't know the hook it runs in reads
auto currentDamages(const Registry& registry, std::vector<int>& seen) -> void
{
    for (const auto& hit : registry.events().readCurrent<Hit>())
        seen.push_back(hit.damage);
}

// Emits a Hit in each of its first 'emits' updates, damage 0 first, and records the damages currentDamages gives in its
// fixed steps and in its updates, which run in the phase 'In'
template<aegis::world::Phase In>
struct CurrentReader : aegis::world::System
{
    explicit CurrentReader(int emits) :
        m_emits(emits)
    {
    }

    [[nodiscard]] auto phase() const -> aegis::world::Phase override { return In; }
    void onFixedUpdate(Registry& registry, float) override { currentDamages(registry, fixed); }
    void onUpdate(Registry& registry, float) override
    {
        currentDamages(registry, updated);
        if (m_emitted < m_emits)
            registry.events().emit(Hit{ m_emitted++ });
    }

    std::vector<int> fixed;
    std::vector<int> updated;

private:
    int m_emits;
    int m_emitted{ 0 };
};

// Emits a Hit as the world begins
struct Starter : aegis::world::System
{
    void onBegin(Registry& registry) override { registry.events().emit(Hit{ 7 }); }
};

auto damages(std::span<const Hit> hits) -> std::vector<int>
{
    std::vector<int> result;
    for (const auto& hit : hits)
        result.push_back(hit.damage);
    return result;
}
}

TEST_SUITE("world::Events")
{
    TEST_CASE("an event type never emitted reads as empty")
    {
        const Events events;
        CHECK(events.read<Hit>().empty());
    }

    TEST_CASE("emitted events are read after the next swap, in emit order, and dropped after the one after")
    {
        Events events;
        events.emit(Hit{ 1 });
        events.emit(Hit{ 2 });
        CHECK(events.read<Hit>().empty()); // Not before the swap

        events.swap();
        CHECK(damages(events.read<Hit>()) == std::vector<int>{ 1, 2 });
        events.emit(Hit{ 3 });
        CHECK(damages(events.read<Hit>()) == std::vector<int>{ 1, 2 }); // Emitting doesn't touch what is read

        events.swap();
        CHECK(damages(events.read<Hit>()) == std::vector<int>{ 3 });
        events.swap();
        CHECK(events.read<Hit>().empty());
    }

    TEST_CASE("each event type has a queue of its own")
    {
        Events events;
        events.emit(Hit{ 7 });
        events.emit(Message{ "hello" });
        events.swap();
        REQUIRE(events.read<Message>().size() == 1);
        CHECK(events.read<Message>()[0].text == "hello");
        CHECK(damages(events.read<Hit>()) == std::vector<int>{ 7 });
    }

    TEST_CASE("an event waits for a fixed step through any number of swaps, and one step reads it")
    {
        Events events;
        events.emit(Hit{ 1 });
        CHECK(events.readStep<Hit>().empty()); // Not before the swap
        events.swap();
        events.emit(Hit{ 2 });
        events.swap(); // No step ran in between
        CHECK(damages(events.readStep<Hit>()) == std::vector<int>{ 1, 2 });
        CHECK(damages(events.read<Hit>()) == std::vector<int>{ 2 });

        CHECK(damages(events.readCurrent<Hit>()) == std::vector<int>{ 2 });
        events.beginStep();
        CHECK(damages(events.readCurrent<Hit>()) == std::vector<int>{ 1, 2 });
        events.endStep();
        CHECK(events.readStep<Hit>().empty());
        CHECK(damages(events.read<Hit>()) == std::vector<int>{ 2 }); // The frame's read goes on
        CHECK(damages(events.readCurrent<Hit>()) == std::vector<int>{ 2 });

        events.emit(Hit{ 3 });
        events.swap();
        CHECK(damages(events.readStep<Hit>()) == std::vector<int>{ 3 });
        CHECK(damages(events.read<Hit>()) == std::vector<int>{ 3 });
    }

    TEST_CASE("events swapped in for no fixed step reach the frame alone, and don't drop the ones that wait")
    {
        Events events;
        events.emit(Hit{ 1 });
        events.swap();
        for (const int damage : { 2, 3 })
        {
            events.emit(Hit{ damage });
            events.swap(false);
            CHECK(damages(events.read<Hit>()) == std::vector<int>{ damage });
            CHECK(damages(events.readStep<Hit>()) == std::vector<int>{ 1 });
        }
        events.emit(Hit{ 4 });
        events.swap();
        CHECK(damages(events.read<Hit>()) == std::vector<int>{ 4 });
        CHECK(damages(events.readStep<Hit>()) == std::vector<int>{ 1, 4 });
    }

    TEST_CASE("the spans of both reads stay valid while events are emitted and a step ends")
    {
        Events events;
        events.emit(Hit{ 1 });
        events.swap();
        events.emit(Hit{ 2 });
        events.swap();
        const auto frame = events.read<Hit>();
        const auto step = events.readStep<Hit>();
        for (int damage = 3; damage < 100; ++damage)
            events.emit(Hit{ damage });
        events.endStep();
        CHECK(damages(frame) == std::vector<int>{ 2 });
        CHECK(damages(step) == std::vector<int>{ 1, 2 });
        CHECK(events.read<Hit>().data() == frame.data());
    }

    TEST_CASE("an event type that can only be moved is read by both, also after it waited for a step")
    {
        Events events;
        events.emit(Parcel{ std::make_unique<int>(1) });
        events.swap();
        events.emit(Parcel{ std::make_unique<int>(2) });
        events.swap();
        REQUIRE(events.readStep<Parcel>().size() == 2);
        CHECK(*events.readStep<Parcel>()[0].content == 1);
        CHECK(*events.readStep<Parcel>()[1].content == 2);
        REQUIRE(events.read<Parcel>().size() == 1);
        CHECK(*events.read<Parcel>()[0].content == 2);
    }

    TEST_CASE("clear drops both the readable and the pending events")
    {
        Events events;
        events.emit(Hit{ 1 });
        events.swap();
        events.emit(Hit{ 2 });
        events.clear();
        CHECK(events.read<Hit>().empty());
        CHECK(events.readStep<Hit>().empty());
        events.swap();
        CHECK(events.read<Hit>().empty());
        CHECK(events.readStep<Hit>().empty());
    }
}

TEST_SUITE("world::World events")
{
    TEST_CASE("every system reads in update N+1 what was emitted in update N, whatever the system order")
    {
        std::vector<std::vector<int>> first;
        std::vector<std::vector<int>> second;
        World world;
        world.addSystem<Pinger<0>>(10, first);
        world.addSystem<Pinger<1>>(20, second);

        world.update(0.016f);
        world.update(0.016f);
        world.registry().events().emit(Hit{ 100 }); // Between updates: read in the next one
        world.update(0.016f);

        const std::vector<std::vector<int>> expected{ {}, { 11, 21 }, { 12, 22, 100 } };
        CHECK(first == expected);
        CHECK(second == expected); // The later system doesn't see the earlier one's emit of the same update
    }

    TEST_CASE("an event emitted by a deferred command is read in the update after the one that runs it")
    {
        World world;
        world.defer([](Registry& registry) { registry.events().emit(Hit{ 5 }); });
        world.update(0.016f); // Runs the command after the swap
        CHECK(world.registry().events().read<Hit>().empty());
        world.update(0.016f);
        CHECK(damages(world.registry().events().read<Hit>()) == std::vector<int>{ 5 });
    }

    TEST_CASE("a system's fixed steps and its updates each read every event once, whatever the frame rate")
    {
        for (const float framesPerSecond : { 30.0f, 60.0f, 144.0f })
        {
            CAPTURE(framesPerSecond);
            World world;
            world.addSystem<Counter>(100);
            for (int frame = 0; frame < 110; ++frame) // The last ones only read
                world.update(1.0f / framesPerSecond);

            const auto* counter = world.registry().context<Counter>();
            const auto expected = std::views::iota(0, 100) | std::ranges::to<std::vector>();
            CHECK(counter->fixed == expected);
            CHECK(counter->updated == expected);
        }
    }

    TEST_CASE_TEMPLATE("readCurrent gives a fixed step its events and every other hook the frame's, whatever the frame rate", Reader,
        CurrentReader<Phase::Update>, CurrentReader<Phase::FixedUpdate>)
    {
        for (const float framesPerSecond : { 30.0f, 144.0f })
        {
            CAPTURE(framesPerSecond);
            World world;
            world.addSystem<Reader>(100);
            for (int frame = 0; frame < 110; ++frame) // The last ones only read
                world.update(1.0f / framesPerSecond);

            const auto* reader = world.registry().context<Reader>();
            const auto expected = std::views::iota(0, 100) | std::ranges::to<std::vector>();
            CHECK(reader->fixed == expected);
            CHECK(reader->updated == expected);
        }
    }

    TEST_CASE("inStep is true in a fixed step alone")
    {
        struct Asker : aegis::world::System
        {
            int steps{ 0 };
            int updates{ 0 };

            void onFixedUpdate(Registry& registry, float) override { steps += registry.events().inStep() ? 1 : 0; }
            void onUpdate(Registry& registry, float) override { updates += registry.events().inStep() ? 1 : 0; }
        };
        World world;
        world.addSystem<Asker>();
        world.begin();
        world.defer([](Registry& registry) { CHECK_FALSE(registry.events().inStep()); });
        world.update(0.1f);
        const auto& asker = *world.registry().context<Asker>();
        CHECK(std::cmp_equal(asker.steps, world.time().steps));
        CHECK(asker.steps > 1);
        CHECK(asker.updates == 0);
        CHECK_FALSE(world.registry().events().inStep());
    }

    TEST_CASE("an event emitted just before a pause of 100 updates reaches one step after it, those of the pause none")
    {
        for (const auto mode : { UpdateMode::Play, UpdateMode::Edit })
        {
            CAPTURE(static_cast<int>(mode));
            World world;
            world.fixedStep().setStep(0.25f);
            world.addSystem<Counter>(102);
            world.update(0.25f); // Emits 0

            if (mode == UpdateMode::Play)
                world.setTimeScale(0.0f);
            for (int frame = 0; frame < 100; ++frame) // Emits 1 to 100
                world.update(0.25f, mode);
            const auto* counter = world.registry().context<Counter>();
            CHECK(counter->fixed.empty());

            world.setTimeScale(1.0f);
            world.update(0.5f); // Two steps, then emits 101
            CHECK(counter->fixed == std::vector<int>{ 0 });
            world.update(0.25f);
            CHECK(counter->fixed == std::vector<int>{ 0, 101 });
            CHECK(counter->updated == (std::views::iota(0, 102) | std::ranges::to<std::vector>())); // The updates miss none
        }
    }

    TEST_CASE("an event emitted as a world begins to play after it was edited reaches a fixed step")
    {
        World world;
        world.fixedStep().setStep(0.25f);
        world.addSystem<Counter>(0);
        world.addSystem<Starter>();
        world.begin(UpdateMode::Edit);
        world.update(0.25f, UpdateMode::Edit);
        world.begin();
        world.update(0.25f);
        CHECK(world.registry().context<Counter>()->fixed == std::vector<int>{ 7 });
    }

    TEST_CASE("reset drops the events that wait for a fixed step, and ends a pause for those emitted after it")
    {
        World world;
        world.fixedStep().setStep(0.25f);
        world.addSystem<Counter>(0);
        world.registry().events().emit(Hit{ 1 });
        world.update(0.125f); // Runs no step, so the event waits
        world.setTimeScale(0.0f);
        world.update(0.125f);
        REQUIRE(damages(world.registry().events().readStep<Hit>()) == std::vector<int>{ 1 });

        world.reset();
        world.addSystem<Counter>(0);
        world.registry().events().emit(Hit{ 2 });
        world.update(0.25f);
        CHECK(world.registry().context<Counter>()->fixed == std::vector<int>{ 2 });
    }

    TEST_CASE("reset drops the events")
    {
        World world;
        world.registry().events().emit(Hit{ 1 });
        world.update(0.016f);
        world.registry().events().emit(Hit{ 2 });
        world.reset();
        CHECK(world.registry().events().read<Hit>().empty());
        world.update(0.016f);
        CHECK(world.registry().events().read<Hit>().empty());
    }

    TEST_CASE("a world is its registry's context")
    {
        World world;
        CHECK(world.registry().context<World>() == &world);
        world.reset();
        CHECK(world.registry().context<World>() == &world);
    }
}

TEST_SUITE("world::Registry::unusedId")
{
    TEST_CASE("gives a non-zero ID that createWithId accepts")
    {
        Registry registry;
        const auto id = registry.unusedId();
        CHECK(id != 0);
        const auto entity = registry.createWithId(id);
        REQUIRE(entity);
        CHECK(registry.find(aegis::StableId{ id }) == entity);
    }
}
