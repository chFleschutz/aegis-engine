#include <doctest/doctest.h>

import std;
import aegis.rhi;

TEST_SUITE("rhi::ResourcePool")
{
    using aegis::rhi::ResourceHandle;
    using aegis::rhi::ResourcePool;

    TEST_CASE("stores a resource and returns it through its handle")
    {
        ResourcePool<int> pool;
        auto handle = pool.push(42);

        CHECK(handle.isValid());
        CHECK(handle.index() == 0);
        CHECK(handle.generation() == 0);
        CHECK(pool.get(handle) == 42);
    }

    TEST_CASE("hands out distinct indices for successive resources")
    {
        ResourcePool<int> pool;
        auto a = pool.push(1);
        auto b = pool.push(2);
        auto c = pool.push(3);

        CHECK(a.index() == 0);
        CHECK(b.index() == 1);
        CHECK(c.index() == 2);
        CHECK(pool.get(a) == 1);
        CHECK(pool.get(b) == 2);
        CHECK(pool.get(c) == 3);
    }

    TEST_CASE("pop returns the resource and frees its slot for reuse")
    {
        ResourcePool<int> pool;
        auto handle = pool.push(7);

        CHECK(pool.pop(handle) == 7);

        // The freed slot index is reused, but with a bumped generation so the old handle is stale.
        auto reused = pool.push(99);
        CHECK(reused.index() == handle.index());
        CHECK(reused.generation() == handle.generation() + 1);

        SUBCASE("the stale handle no longer equals the live one")
        {
            CHECK(reused != handle);
            CHECK(pool.get(reused) == 99);
        }
    }

    TEST_CASE("replace swaps the resource without invalidating the handle")
    {
        ResourcePool<int> pool;
        auto handle = pool.push(10);

        CHECK(pool.replace(handle, 20) == 10);
        CHECK(handle.generation() == 0); // no generation bump
        CHECK(pool.get(handle) == 20);
    }

    TEST_CASE("a returned reference keeps its address while the pool grows")
    {
        ResourcePool<int> pool;
        auto handle = pool.push(42);
        const int* address = &pool.get(handle);

        // Far past the initial capacity, with no freed slot to reuse, so the pool has to grow.
        for (int i = 0; i < 1000; ++i)
        {
            static_cast<void>(pool.push(i));
        }

        // Compare addresses only: reading through a dangling reference would be undefined.
        CHECK(&pool.get(handle) == address);
        CHECK(pool.get(handle) == 42);
    }

    TEST_CASE("freed slots are reused oldest first")
    {
        ResourcePool<int> pool;
        auto a = pool.push(1);
        auto b = pool.push(2);
        auto c = pool.push(3);

        pool.pop(b);
        pool.pop(a);
        pool.pop(c);

        CHECK(pool.push(4).index() == b.index());
        CHECK(pool.push(5).index() == a.index());
        CHECK(pool.push(6).index() == c.index());
        CHECK(pool.push(7).index() == 3); // no slot left to reuse
    }

    TEST_CASE("a slot's generation reaches the mask value before it wraps")
    {
        ResourcePool<int> pool;
        const std::uint32_t mask = ResourceHandle<int>::GenerationMask;

        // One slot reused over and over takes every generation in turn, GenerationMask included.
        for (std::uint32_t generation = 0; generation <= mask; ++generation)
        {
            auto handle = pool.push(static_cast<int>(generation));
            REQUIRE(handle.index() == 0);
            REQUIRE(handle.generation() == generation);
            pool.pop(handle);
        }

        CHECK(pool.push(0).generation() == 0);
    }

    TEST_CASE("isAlive is true for a live handle and false for the invalid one")
    {
        ResourcePool<int> pool;
        auto handle = pool.push(1);

        CHECK(pool.isAlive(handle));
        CHECK_FALSE(pool.isAlive(ResourceHandle<int>{}));
        CHECK_FALSE(pool.isAlive(ResourceHandle<int>{ 5, 0 })); // past every slot
    }

    TEST_CASE("isAlive is false for a freed handle, also after its slot is reused")
    {
        ResourcePool<int> pool;
        auto freed = pool.push(1);
        pool.pop(freed);
        CHECK_FALSE(pool.isAlive(freed));

        auto reused = pool.push(2);
        REQUIRE(reused.index() == freed.index());
        CHECK(pool.isAlive(reused));
        CHECK_FALSE(pool.isAlive(freed));
    }

    TEST_CASE("replace keeps the handle alive")
    {
        ResourcePool<int> pool;
        auto handle = pool.push(1);
        static_cast<void>(pool.replace(handle, 2));

        CHECK(pool.isAlive(handle));
    }
}
