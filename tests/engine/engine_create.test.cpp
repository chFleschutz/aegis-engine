#include <doctest/doctest.h>

import std;
import aegis.engine;

// Engine::create's checks of its AppDesc, which fail before any window or device is made.

TEST_SUITE("engine::Engine::create")
{
    TEST_CASE("fails without an asset store")
    {
        const auto engine = aegis::Engine::create({ .title = "no store", .headless = true, .pipelineCache = false });
        REQUIRE_FALSE(engine.has_value());
        CHECK(engine.error().code == aegis::EngineErrorCode::InvalidArguments);
        CHECK(engine.error().message.contains("AppDesc::assetStore"));
    }
}
