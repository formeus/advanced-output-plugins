# Resolume Arena FFGL plugins (macOS)

This repo hosts **five independent FFGL plugins** for Resolume Arena, each in
its own top-level folder as a fully standalone CMake project (own
`project()` call, own `build/`, own `install_dev` target, own copy of any
shared-shaped source it needs). Building or editing one plugin cannot affect
another — that independence is intentional, not an oversight, confirmed
explicitly by the user more than once; see each plugin's own `CLAUDE.md` for
why.

- **`SliceEdge/`** — colors/animates the alpha edge (border) of a clip
  shaped into a slice. See `SliceEdge/CLAUDE.md`.
- **`Chaser/`** — reads Resolume's Advanced Output slices from disk, one
  instance gates a whole wall's opacity per slice, per a step sequence you
  either build with Pattern presets or author visually in the companion
  `Chaser/SequenceEditor/` web app. Step is externally driven (Resolume's
  own BPM Sync/Timeline/FFT), no internal clock. See `Chaser/CLAUDE.md`.
- **`Bumper/`** — sibling of Chaser, same foundation, but a hands-on
  percussive transport (Next/Previous/Blast/Auto Reset) instead of an
  animatable Step. See `Bumper/CLAUDE.md`.
- **`Random/`** — sibling of Chaser, same foundation, but periodically
  reshuffles a genuinely random subset of slices instead of using a
  Sequence/Pattern. See `Random/CLAUDE.md`.
- **`Outliner/`** — sibling of Chaser, same foundation, but strokes an
  outline *inside* each slice (with optional tapered lines running around
  each perimeter) instead of gating the slice's full opacity. The sequence
  gates the outline; Phase/Length/Count animate the line on top of it. Also
  carries the good `SliceEdge` effects (Rotating Rays, Side To Side, Up &
  Down, Chaser wave, Rainbow, Glow, 2nd Edge, Inner Color). See
  `Outliner/CLAUDE.md`.

`Bumper/`, `Random/` and `Outliner/` each carry their **own copies** of
`ScreenSetupParser.{h,cpp}` (and, for Bumper/Outliner,
`SequenceFileParser.{h,cpp}`) and the point-in-quad shader logic, copied
verbatim from `Chaser/` rather than shared via a library — a bug fix to that
logic needs to be applied to each copy that needs it, by design (see
`Bumper/CLAUDE.md` / `Random/CLAUDE.md` for why a shared "ChaserCore"
library was considered and rejected). `Outliner/` additionally copies
`ColorParam.h` and `SharedClock.{h,cpp}` out of `SliceEdge/`; nothing ever
goes back into `SliceEdge/`, which the user has asked to leave alone.

**SliceEdge vs Outliner** — they look similar on screen and are genuinely
different plugins. SliceEdge *discovers* the slice shape by ray-marching a
clip's alpha channel (one instance per slice); Outliner *reads* the real
`InputRect` corners out of the XML (one instance per wall). Knowing the
corners is why Outliner's stroke and perimeter walk are exact closed-form
arithmetic instead of a march plus an approximation.

**Naming note**: `SliceEdge` has its own internal `Effect` submode literally
named "Chaser" (an unrelated perimeter light-wave effect) — don't confuse it
with the standalone `Chaser` plugin (or its `Bumper`/`Random` siblings).

## What's actually shared between them

Only things that are **tooling/SDK, not plugin code**:

- `vendor/ffgl/` — Resolume's official FFGL 2.x C++ SDK (git submodule).
- `cmake/Info.plist.in` — generic macOS bundle Info.plist template.
- `scripts/install_dev.sh` — generic script (takes a bundle path as `$1`)
  that symlinks a built `.bundle` into
  `~/Documents/Resolume/Extra Effects/`.

Both plugins reference these via a relative `${CMAKE_SOURCE_DIR}/..` path
from inside their own `CMakeLists.txt` (see `REPO_ROOT` in each). Nothing
else is shared — no shared `src/`, no unifying top-level CMakeLists.txt.

## Build all

```sh
cmake -S SliceEdge -B SliceEdge/build
cmake --build SliceEdge/build --target install_dev

cmake -S Chaser -B Chaser/build
cmake --build Chaser/build --target install_dev

cmake -S Bumper -B Bumper/build
cmake --build Bumper/build --target install_dev

cmake -S Random -B Random/build
cmake --build Random/build --target install_dev

cmake -S Outliner -B Outliner/build
cmake --build Outliner/build --target install_dev
```

## Advanced Output XML: follow `presetFile`

`Preferences/AdvancedOutput.xml` collapses to a ~220-byte pointer
(`<ScreenSetup presetFile="…">`, no `<screens>`) the moment a *named* screen
setup is loaded in Arena; the geometry moves to
`Presets/Advanced Output/<name>.xml`, which additionally wraps it in an
`<XmlState>` envelope. A parser that doesn't follow the pointer sees zero
slices and the plugin looks broken. All four copies of
`ScreenSetupParser.{h,cpp}` (Chaser/Bumper/Random/Outliner) handle this and
report the file the geometry really came from so reloads can mtime-gate on
it. Full
detail in `Chaser/CLAUDE.md` → "AdvancedOutput.xml is not always the
geometry".

## Composition coordinates are top-left, OpenGL's `uv` is bottom-left

The point-in-quad fragment shader (`Chaser/shaders/chaser.frag` and its
verbatim copies in `Bumper/`, `Random/`, `Outliner/`) must build its test
point as

```glsl
vec2 pixelPos = vec2( uv.x, 1.0 - uv.y ) * CanvasSizePx;
```

`InputRect` in the Advanced Output XML is measured from the **top** left of
the composition; OpenGL's `uv` origin is the **bottom** left. Dropping the
flip mirrors every slice about the composition's horizontal centre line.

This shipped broken for a long time because it is **invisible on a
vertically symmetric wall**: the mirrored slice lands where another slice
already is, the mask still lines up, and only the *order* of the chase looks
wrong. That is precisely why it presented to the user as *"the plugin is
still playing the old slice positions"* and cost a full round of work aimed
at the sequence data. Full write-up in `Chaser/CLAUDE.md` → "Key
implementation details".

**Debugging rule that follows from it:** when slice positions look wrong,
first compare the plugin's own per-slice log lines (`Chaser:   slice[i] ...
quad(...)`, printed on every reparse) against Arena, and check for a Y mirror
(`1080 - y`), *before* suspecting sequences, staleness or the parser.

**Cheaper still, and it needs nobody:** render the real shader offscreen and
measure it yourself. An offscreen `CGLCreateContext` + FBO, the same
`SliceData` texture upload the plugin does, `glReadPixels` to raw RGBA, and a
~15-line stdlib-only Python PNG writer settles a geometry question in one
pass with no Resolume and no GUI. This is how `Outliner/` was verified before
the user ever loaded it — see `Outliner/CLAUDE.md` → "Verifying without
Resolume".

## Sequence Editor (companion web app)

One-time: `Chaser/SequenceEditor/install.sh` installs a `chaser` command and
`~/Applications/Chaser Sequence Editor.app` — a real Cocoa app (WKWebView on
the local server) with its own Dock icon. `chaser` opens it; `chaser --help`
lists the rest.

Sequences the user authors by hand also store **position anchors** — where on
the wall each clicked slice was at the time — so moving slices in Arena can
re-resolve every step to the slice nearest its original place instead of
chasing stale names. Refresh offers it; the `⟳` button in the Sequences
sidebar runs it on demand. See `Chaser/CLAUDE.md` → "Position anchors".
Note that this remap is legitimately a no-op when slices only nudged and none
swapped places — a no-op there is the *correct* answer, not a failure.

Read `Chaser/CLAUDE.md` → "Launching the editor" before touching any of it.
Two non-obvious constraints are load-bearing: the bundle executable **must**
be a compiled binary (a shell script gets denied by TCC on `~/Documents`
with no prompt, and would have no Dock icon), and the `WKUIDelegate`
alert/confirm/prompt methods **must** stay implemented or half the editor's
buttons silently do nothing. That file also records two testing traps that
produce convincing false negatives.

## Communication norms (applies to all plugins)

- The user writes in Slovenian; respond in whatever language they use.
- The user does all in-Resolume testing (often with screenshots) and reports
  back — treat their description of on-screen behavior as ground truth over
  your own reasoning about the shader/code. After any shader change, remind
  them to remove/re-add the effect (or restart Resolume) — disk-loaded
  shaders only reload at `InitGL`, which runs once per instance load.
- **What they see is ground truth; what they think caused it is a hypothesis.**
  "The plugin is playing the old slice positions" turned out to be a mirrored
  Y axis in the shader. Both readings fit the words exactly and lead to
  completely different fixes, so reproduce the geometry numerically before
  choosing one. When on-screen positions are the complaint, **ask for a
  screenshot of Resolume's output with slice outlines visible** and measure
  the lit rectangles against the XML — that single image settled a question
  several rounds of reasoning could not.
- Prefer researching Resolume/FFGL-specific behavior (WebSearch/WebFetch:
  Resolume forums, resolume.com/support docs) over guessing when the
  question is host-specific.
- Commit with detailed messages explaining the *why*, matching the existing
  `git log` style.
