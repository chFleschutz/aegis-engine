#!/usr/bin/env bash
# Fails when code uses something AGENTS.md confines to a few places:
#
#   - glm, the oracle of aegis.math (docs/adr/0013-own-generic-row-major-math-library.md): included
#     only in tests/math/ and tools/bench_math/, and linked (glm::glm) only by their targets.
#   - std::print / std::println in the engine library: library code reports through aegis::log, so
#     under aegis/ only the log's own stderr sink (aegis/core/log.cpp) and the launcher's --help and
#     --dump-asset output (aegis/launch/, and launchGame in aegis/engine/launch.cpp) print.
#
#   tools/check-confined-uses.sh
#
# Checks every tracked file and lists each offender as file:line. The Format job in
# .github/workflows/build.yml runs it.

set -euo pipefail

cd "$(git rev-parse --show-toplevel)"

glm_places=(':!tests/math/' ':!tools/bench_math/' ':!external/')

glm=$({
    git grep -nE '#[[:space:]]*include[[:space:]]*[<"]glm/' -- "${glm_places[@]}" || true
    git grep -nE 'glm::glm' -- '*CMakeLists.txt' '*.cmake' "${glm_places[@]}" || true
})
print=$(git grep -nE 'std::print(ln)?[[:space:]]*\(' -- 'aegis/' ':!aegis/core/log.cpp' ':!aegis/launch/' ':!aegis/engine/launch.cpp' || true)

status=0
if [[ -n "$glm" ]]; then
    echo "error: glm is aegis.math's test oracle; only tests/math/ and tools/bench_math/ include or link it." >&2
    echo "Use aegis.math (math::Float3, math::Float4x4, ...) instead:" >&2
    sed 's/^/  /' <<<"$glm" >&2
    status=1
fi
if [[ -n "$print" ]]; then
    echo "error: library code doesn't print; log degraded behaviour with aegis::log and return errors:" >&2
    sed 's/^/  /' <<<"$print" >&2
    status=1
fi
if [[ $status -eq 0 ]]; then
    echo "glm and std::print stay where AGENTS.md confines them."
fi
exit $status
