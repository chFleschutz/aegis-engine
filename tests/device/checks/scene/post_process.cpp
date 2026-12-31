module aegis.test;

import std;

namespace aegis::test
{
namespace
{
const RegisterSceneCheck<PostProcessCheck> registered{ {
    .name = "post-process",
    .summary = "the main camera's PostProcess is kept when the frame graph is rebuilt",
    .reference = "scene-post-process.png",
    .paths = CheckPaths::CpuDriven,
} };
}
}
