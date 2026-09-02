# Random — native FFGL plugin for Resolume Arena (macOS)

Sibling of `../Chaser/`, built from the same [Hybrid Constructs Chaser
suite](https://hybridconstructs.com/support/chaser/plugins/) documentation
("Random" section). Same "read Advanced Output XML from disk, one instance
covers the whole wall" architecture, but no Sequence/Pattern concept at
all — it periodically reshuffles a genuinely random subset of slices and
chases them. Read `../Chaser/CLAUDE.md` first for the shared foundation
(XML parsing, rotated-quad rendering, mtime-gated live reload) before this
file, which only covers what's different.

This folder is a **standalone CMake project**, sharing only the repo-root
FFGL SDK/tooling with the sibling plugins — never source code.
`ScreenSetupParser.{h,cpp}` and the shader pair are **deliberate verbatim
copies** of Chaser's (confirmed choice over a shared library, see
`../Bumper/CLAUDE.md` for the same reasoning). Random does **not** copy
`SequenceFileParser` — it has no Sequence File mode, nothing to parse.

## What's different from Chaser

- **No Sequence/Pattern params at all.** Random generates its own step
  membership internally (a randomly-sized, randomly-chosen subset of the
  filtered slice list), so there's nothing to select a Sequence or Pattern
  for.
- **`Max Slices`** (1–7, hard-capped in code to
  `min(maxSlices, 7, totalSlots/2)` — this exact rule, including the 7 cap
  and the half-of-available cap, is copied directly from the real product's
  documentation, not invented) controls how large the random subset can be;
  the actual count drawn each reshuffle is uniformly random in
  `[1, maxAllowed]`.
- **`Speed`** denormalizes to a reshuffle interval in seconds (same
  higher-is-faster inversion as Bumper's Fade Speed/Blast Speed), and
  doubles as the Sustain/Release envelope's window length basis — "how fast
  slices fade out and the next random selection is made," per the docs.
- **Genuinely random, not deterministic.** Chaser's own `Random` *Pattern*
  option is a pure hash of `(step, seed)` so every instance computes the
  same result independently (needed when there could be many instances).
  This plugin has no such constraint (one instance per wall) and the user
  explicitly wants real randomness ("I love random number generation"), so
  it uses an instance-local `std::mt19937` seeded from `std::random_device`
  — no seed param, no reproducibility, by design.
- **Envelope uses a `selectionHistory` deque** (most-recent-first, capped
  at 40 entries) of `(chosen slice names, timestamp)` pairs instead of
  Bumper's `(stepIndex, timestamp)` — membership test per slice is a plain
  `std::find` against the chosen-names vector, not `isActiveAt`, since
  there's no Pattern/Sequence File logic to consult.
- **No `Sort Direction`.** A random subset has no ordering concept, so this
  param is dropped entirely rather than kept-but-unused.

## Shared-with-Chaser bug fixes applied here

- **Y flip in the fragment shader** (`shaders/*.frag`): `pixelPos` must be
  `vec2( uv.x, 1.0 - uv.y ) * CanvasSizePx`. OpenGL's `uv` origin is
  bottom-left, Resolume's `InputRect` is top-left; without the flip every
  slice is mirrored about the composition's horizontal centre line. Invisible
  on a vertically symmetric test wall, which is why it survived so long. See
  `Chaser/CLAUDE.md` -> "Key implementation details" for the full write-up.

## Excluded on purpose (don't re-propose)

- **No `Screensetup Path` text param** — same reasoning as Chaser (see
  `../Chaser/CLAUDE.md` architecture history #4): the real product's panel
  has no such field, `ResolveScreensetupPath` always resolves the standard
  location.

- Everything already excluded for Chaser/Bumper (no live Slice-geometry
  API, no Blend Mode param, no Fill/Stretch implementation yet) — see
  `../Chaser/CLAUDE.md`.
- **No shared library with Chaser/Bumper** — confirmed, full independence.
- **No real "View" feature** (real product: named, app-authored slice
  subsets) — `Screen Filter` (substring on Screen name, already built for
  Chaser) is the deliberate v1 stand-in; building actual Views into
  `Chaser/SequenceEditor/` is future scope, ask before building it.
- **No seed/determinism param** — see "genuinely random" above; don't add
  one to make it match Chaser's Pattern=Random behavior, that's the wrong
  plugin for that use case.

## Build / install / test loop

Run from **inside this folder** (its own CMake project root):

```sh
cmake -S . -B build
cmake --build build --target Random
cmake --build build --target install_dev
```

Same shader-reload caveat as Chaser (remove/re-add the effect after a
shader edit); same live mtime-reload for the screensetup XML.

## Communication norms

Same as `../Chaser/CLAUDE.md` — user writes in Slovenian, does all in-app
testing and reports back, prefer researching Resolume/FFGL specifics over
guessing.
