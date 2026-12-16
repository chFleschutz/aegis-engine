# Subproject use

Decided 2026-10-17.

Make paths subproject-safe now (3.5, [#65](https://github.com/chFleschutz/aegis-engine/issues/65)). How a game consumes the engine
(subproject, package, install rules) is part of the export step, which
[`0007-engine-hosts-the-game.md`](0007-engine-hosts-the-game.md) leaves to [#134](https://github.com/chFleschutz/aegis-engine/issues/134).

Answered by [`0019-engine-is-a-subproject.md`](0019-engine-is-a-subproject.md): a game uses the engine as a
subproject, and only a Shipping game installs.
