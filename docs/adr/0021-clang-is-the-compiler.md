# Clang is the engine's compiler; MSVC is not supported

Decided 2026-12-27.

The engine and its games build with Clang (`clang++`) on Windows and Linux. Microsoft's compiler (`cl`) is no longer
supported: a change needn't build with it, and code takes no workaround for it. Clang on Windows still uses Microsoft's
standard library, runtime and Windows SDK, so Visual Studio or its Build Tools stay a requirement there; a developer
shell doesn't. Why: MSVC never built the engine (internal compiler errors in `render_graph`) and no CI job tried it,
it gets new C++ features later than Clang, which the engine wants early (modules, structured binding packs, later
C++26 reflection), and it needs a developer shell outside Visual Studio. Clang gives one compiler, and one set of errors,
on both platforms. The cost is that a project built with `cl` can't use the engine as a subproject, and that no second
compiler checks the code. → [#1190](https://github.com/chFleschutz/aegis-engine/issues/1190).

**Considered options**
- *Keep the MSVC presets until it catches up:* they promise a build that doesn't work, and the workarounds stay.
- *GCC as the second compiler on Linux:* open, not decided here. It would check the code against another compiler
  without holding it back as much.
