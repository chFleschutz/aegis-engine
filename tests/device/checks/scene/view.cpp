module aegis.test;

import std;

namespace aegis::test
{
namespace
{
const RegisterSceneCheck<SecondViewCheck> registered{ {
    .name = "view",
    .summary = "a second camera's view of its own size, shown in the UI and resized halfway",
} };
}
}
