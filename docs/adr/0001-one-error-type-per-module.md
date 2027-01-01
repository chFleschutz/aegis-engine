# Error types: one type per module, same shape

Formerly D1. Decided 2026-10-17, amended 2026-12-30: the cause an `Error` carries is the error of
whichever lower module failed, not only rhi's.

Each module's `Error` is `{ ErrorCode code; std::string message; }` plus one optional field for each
lower module whose error can be its cause, named after that module: `std::optional<rhi::Error> rhi`
where the device fails (assets, render_graph, renderer), and `serialize`, `reflect`, `assets`, `ui`
or `hierarchy` further up (serialize, the asset library, the editor core). A module whose failures
have no lower module's error behind them has no such field (platform, reflect, audio, ui). rhi keeps
`{code, debug location}`. An `Error` is built with `makeError(code, msg)` or a `makeError` overload
that takes the lower module's error, and printed only through the module's
`describe(const Error&)`, which prints the cause with the lower module's `describe`. Wrapping adds
context and copies the cause; it never re-stringifies. Why: callers branch on module codes
(`NotReady`, `OutOfDate`, `FormatNotSupported`); the problem is lost causes, not the number of
types. The first text named only `rhi::Error` as the cause; the modules above serialize, reflect and
ui fail for causes that are not the device's, and the same rule holds for them with a field of
their own. → 3.2
([#59](https://github.com/chFleschutz/aegis-engine/issues/59)–[#62](https://github.com/chFleschutz/aegis-engine/issues/62)).

The calls made for scripts are an exception: they return no `Error` but log their own failures
([0026](0026-calls-for-scripts-report-their-own-failures.md)).

Where an `Error` falls short of this (a cause kept as text, an interface that still returns a
`std::string`), AGENTS.md's "Known deviations" lists it.
