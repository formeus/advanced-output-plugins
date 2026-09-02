# Bumper — native FFGL plugin for Resolume Arena (macOS)

Sibling of `../Chaser/`, built from the same [Hybrid Constructs Chaser
suite](https://hybridconstructs.com/support/chaser/plugins/) documentation
("Bumper" section). Same "read Advanced Output XML from disk, one instance
covers the whole wall" architecture, but a hands-on percussive transport
instead of an animatable Step param: Next/Previous tap buttons, a Blast
auto-advance, and an Auto Reset idle timer — read `../Chaser/CLAUDE.md`
first for the shared foundation (XML/JSON parsing, rotated-quad rendering,
mtime-gated live reload) before this file, which only covers what's
different.

This folder is a **standalone CMake project**, sharing only the repo-root
FFGL SDK/tooling with the sibling plugins (`../SliceEdge/`, `../Chaser/`,
`../Random/`) — never source code. `ScreenSetupParser.{h,cpp}`,
`SequenceFileParser.{h,cpp}`, and the shader pair are **deliberate verbatim
copies** of Chaser's, not shared/linked — a bug fix in the XML parser needs
to be applied here too if it applies. This was an explicit choice (asked
and confirmed) over a shared "ChaserCore" library, to keep every plugin's
build 100% independent of the others.

## What's different from Chaser

- **No animatable Step param.** Instead: `Next`/`Previous` (`FF_TYPE_EVENT`
  momentary buttons — see `vendor/ffgl/source/lib/ffgl/FFGL.h:420` and the
  SDK's own usage pattern in
  `vendor/ffgl/source/plugins/Events/FFGLEvents.cpp:47,72-75`), `Blast`
  (boolean — while held, auto-advances at `Blast Speed` steps/sec), and
  `Auto Reset`/`Reset Delay` (snaps back to step 0 after N idle seconds).
- **Has its own instance-local clock.** Unlike Chaser (zero internal clock,
  fully externally driven), Bumper genuinely needs to track real elapsed
  time (since last button press, for Blast pacing and Auto Reset) — but
  this is `std::chrono::steady_clock::now()` called directly per-instance,
  **not** a shared/static clock like SliceEdge's old `SharedClock`. There's
  only ever one Bumper instance per wall, so there's no cross-instance sync
  problem to solve, just per-instance "when did I last change step"
  bookkeeping.
- **`Fade Speed` replaces `Speed`/`Fade Time`.** Denormalizes to a per-step
  envelope duration in seconds (`kFadeDurationMin=0.1s`..`kFadeDurationMax
  =4.0s`, inverted so higher param = faster = shorter). Combined with
  `Echoes`, gives `envelopeWindowSeconds = fadeStepDurationSeconds * (1 +
  Echoes)`.
- **Sustain/Release envelope uses real elapsed time, not a synthetic
  fraction.** Chaser could compute `t` directly from its animatable Step
  param's fractional part. Bumper has no such continuous position, so it
  keeps a `stepHistory` deque (most-recent-first, capped at 40 entries) of
  `(stepIndex, timestamp)` pairs — every Next/Previous/Blast-tick/Auto-Reset
  pushes a new entry — and for each slice, walks backward through that
  history (bounded by `age > envelopeWindowSeconds`) looking for the most
  recent step where it was active, then applies the identical Sustain/
  Release curve math as Chaser using `t = age / envelopeWindowSeconds`.
- Pattern/Sequence File membership logic (`isActiveAt`, `WindowStart`,
  `InWindow`, `Hash`, `Split`, `Trim`, the mtime-gated reload, filter/sort/
  cap) is a **verbatim copy** of Chaser's — only the *position* (`Step`
  param vs. `stepHistory`) differs, not the membership rules.

## Shared-with-Chaser bug fixes applied here

- **Y flip in the fragment shader** (`shaders/*.frag`): `pixelPos` must be
  `vec2( uv.x, 1.0 - uv.y ) * CanvasSizePx`. OpenGL's `uv` origin is
  bottom-left, Resolume's `InputRect` is top-left; without the flip every
  slice is mirrored about the composition's horizontal centre line. Invisible
  on a vertically symmetric test wall, which is why it survived so long. See
  `Chaser/CLAUDE.md` -> "Key implementation details" for the full write-up.

## Excluded on purpose (don't re-propose)

- **No `Screensetup Path`/`Sequence File Path` text params** — same
  reasoning as Chaser (see `../Chaser/CLAUDE.md` architecture history #4):
  the real product's panel has no such fields, `ResolveScreensetupPath`/
  `ResolveSequenceFilePath` always resolve the standard location.

- Everything already excluded for Chaser (no live Slice-geometry API, no
  Blend Mode param, no Fill/Stretch implementation yet, no real Views
  feature — Screen Filter is the stand-in) — see `../Chaser/CLAUDE.md`.
- **No shared library with Chaser/Random** — confirmed, full independence
  chosen deliberately (see top of this file).
- **Blast as a single fixed-length auto-run** was considered and rejected
  in favor of "auto-advance while held" — more flexible for live use
  (build a climax, release when it peaks), matches how a boolean param
  naturally maps to MIDI/OSC toggle control too.

## Build / install / test loop

Run from **inside this folder** (its own CMake project root):

```sh
cmake -S . -B build
cmake --build build --target Bumper
cmake --build build --target install_dev
```

Same shader-reload caveat as Chaser (remove/re-add the effect after a
shader edit); same live mtime-reload for the screensetup XML and (in
Sequence File mode) the sequence JSON.

## Communication norms

Same as `../Chaser/CLAUDE.md` — user writes in Slovenian, does all in-app
testing and reports back, prefer researching Resolume/FFGL specifics over
guessing.
