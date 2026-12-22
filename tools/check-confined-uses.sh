#!/usr/bin/env bash
# Fails when code uses something confined to a few places (AGENTS.md, docs/asset-system.md):
#
#   - glm, the oracle of aegis.math (docs/adr/0013-own-generic-row-major-math-library.md): included
#     only in tests/math/ and tools/bench_math/, and linked (glm::glm) only by their targets.
#   - std::print / std::println in the engine library: library code reports through aegis::log, so
#     under aegis/ only the log's own stderr sink (aegis/core/log.cpp) and the launcher's --help and
#     --dump-asset output (aegis/launch/, and launchGame and cookMain in aegis/engine/launch.cpp) print.
#   - the decoding libraries (fastgltf, tinyobjloader, stb-image, meshoptimizer, mikktspace), the importers'
#     (docs/asset-system.md, "Code structure"): named in a CMake file, or their headers included, only in
#     aegis/assets/import/ (aegis-assets-import), tests/, tools/make_icon/ and external/, so a shipped game
#     links none. It sees literal text only; a link that arrives through another target fails a Shipping
#     configure (aegis_add_game's aegis_forbid_links, cmake/AegisGame.cmake).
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

decoder_places=(':!aegis/assets/import/' ':!tests/' ':!tools/make_icon/' ':!external/')
# A whole target name: stb-image-write (the screenshot's include path) is not the decoder.
decoder_targets='(^|[^[:alnum:]_-])(fastgltf|tinyobjloader|stb-image|meshoptimizer|mikktspace)([^[:alnum:]_-]|$)'
decoder_headers='#[[:space:]]*include[[:space:]]*[<"](fastgltf/|tiny_obj_loader\.h|stb/stb_image\.h|meshoptimizer\.h|mikktspace\.h)'

decoders=$({
    git grep -nE "$decoder_targets" -- '*CMakeLists.txt' '*.cmake' "${decoder_places[@]}" || true
    git grep -nE "$decoder_headers" -- "${decoder_places[@]}" || true
})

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
if [[ -n "$decoders" ]]; then
    echo "error: the decoding libraries are the importers'; only aegis-assets-import links them (and tests/, tools/make_icon/)." >&2
    echo "Decode through aegis.assets.importers, or load through an assets::AssetStore:" >&2
    sed 's/^/  /' <<<"$decoders" >&2
    status=1
fi
if [[ $status -eq 0 ]]; then
    echo "glm, std::print and the decoding libraries stay where they are confined."
fi
exit $status
