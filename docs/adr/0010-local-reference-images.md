# Reference images: local comparison

Decided 2026-10-17, amended 2026-12-31 ([#1279](https://github.com/chFleschutz/aegis-engine/issues/1279)): a frame
matches its reference within limits, not in every bit. And ([#1283](https://github.com/chFleschutz/aegis-engine/issues/1283)):
both geometry paths share one image, and a software driver's run compares nothing.

Compare against images from the dev GPU (8.1, [#88](https://github.com/chFleschutz/aegis-engine/issues/88)). lavapipe CI
is not a priority ([#136](https://github.com/chFleschutz/aegis-engine/issues/136), backlog).
CI's lavapipe jobs run the tests that have a reference, for their validation and their other checks, and skip the comparison.

A check has one image. The CPU-driven and the GPU-driven path must draw the same picture, so both compare with it; until
2026-12-31 each had its own, and every pair was equal but for one, which differed by 1 of 255 in 15 pixels.

A frame matches when at most 48 pixels are off by more than 8 of 255 in a channel, and the root mean square of all
channel differences is at most 0.25. Both limits hold at once, over the red, green and blue of every pixel. In an
800×600 frame that lets 48 pixels be off by about 25 in all three channels, and refuses a difference of 1 everywhere.

Why: rounding turned golden tests red. Of 276 mismatches recorded in agent sessions, 161 were off by at most 2 of 255,
from run to run ([#1033](https://github.com/chFleschutz/aegis-engine/issues/1033)) or after a driver update
([#762](https://github.com/chFleschutz/aegis-engine/issues/762)). Each was answered with new images, which added 104 MB
to the history in December 2026. Replaying those updates under this rule cuts that to 45 MB, and to 26 MB with better
compression; allowing 480 pixels saved no more. The cost: 32 of the 86 recorded mismatches larger than 8 touched 48
pixels or fewer and could now pass, so a check whose subject is that small reads its pixels itself.

**Considered options**
- *Every bit (until 2026-12-31):* nothing passes unseen, but a red test says little about the change.
- *A largest difference per channel* (`--compare --tolerance`)*:* one pixel at an edge that flips fails it, while a small
  shift of the whole image passes. It stays for two runs of one build.
