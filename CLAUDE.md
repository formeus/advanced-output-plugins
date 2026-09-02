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

Each plugin reaches these via a relative `${CMAKE_SOURCE_DIR}/..` path from
inside its own `CMakeLists.txt` (see `REPO_ROOT` in each). Nothing else is
shared — no shared `src/`, no unifying top-level CMakeLists.txt.

**tinyxml2 is not shared either**, and the three XML-reading plugins don't
even agree on how to vendor it: `Chaser/`, `Bumper/` and `Random/` each carry
their own `vendor/tinyxml2` **git submodule** (three separate `.gitmodules`
entries, all pinned to the same commit), while `Outliner/` carries
`tinyxml2.{h,cpp}` as **two plain files** committed directly. Both work; the
difference is only that Outliner was built later and the copied pair is the
same independence principle taken one step further. Don't "tidy" them into
agreement — that is the shared library that was already rejected, wearing a
different hat.

A clone therefore needs `--recurse-submodules` (or
`git submodule update --init --recursive`). Without it, CMake cannot
configure *any* plugin, because `vendor/ffgl` is empty.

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

## `README.md` vs the `CLAUDE.md` files

There are now two kinds of documentation here and they are **not**
interchangeable:

- **`README.md`** (repo root) is for a person arriving cold: what the five
  plugins are, requirements, how to build, what each parameter does, how to
  install and drive the Sequence Editor. It states *what is true*, not how it
  was arrived at.
- **`CLAUDE.md`** (root and one per plugin) is the reasoning: why a decision
  went the way it did, which plausible alternative was rejected and on what
  evidence, and above all the traps — the failures that look like something
  else. None of that belongs in the README.

The overlap is deliberate but small. Three things are repeated into the
README because a user hits them early and cannot deduce them: the Advanced
Output `presetFile` pointer, that disk-loaded shaders reload only at instance
load, and that Panel Size X/Y is one panel in pixels rather than a count.

**Keep the README honest when the code changes.** It contains facts pulled
out of the source — parameter lists from each plugin's `PT_` constants, paths
from `server.py`, the rescan wording from `install_dev.sh`'s own output, the
port from `chaser-editor`. Adding or renaming a parameter, moving a path, or
changing a default makes it wrong, and unlike a `CLAUDE.md` note nobody will
notice. Check it against the source rather than from memory — that is how it
was written.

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

The same canvas has a second mode: **Pixelmap**, which draws every slice as
an LED test card and exports the wall as a PNG. It touches no plugin — it is
an image made in a browser and written to disk. `SLICE_DEFAULTS` in
`static/pixelmap.js` is deliberately **the user's own working setup**, not
neutral house style, so every new project starts out looking like his current
one; the harness must therefore pin its own baseline rather than assert those
values. See `Chaser/CLAUDE.md` → the pixelmap sections.

Read `Chaser/CLAUDE.md` → "Launching the editor" before touching any of it.
Two non-obvious constraints are load-bearing:

- The bundle executable **must** be a compiled binary. A shell script gets
  denied by TCC on `~/Documents` with no prompt, and would have no Dock icon.
- All four `WKUIDelegate` methods **must** stay implemented. Unimplemented,
  `alert`/`confirm`/`prompt` are no-ops that make half the editor's buttons
  do nothing, and a missing `runOpenPanelWithParameters` means the Logo
  button never opens a file picker — which presented as "I can't upload the
  logo" and looked like a server bug. Its Cancel must hand back `nil`, not
  `@[]`, or reselecting the same file fires no change event.

File drops are swallowed at **window** level, not on the canvas: a drop the
page doesn't handle makes the web view navigate to the file, replacing the
editor with a bare image and no way back except relaunching.

**Debugging rule:** when something in that window does nothing *at all*,
suspect a missing `WKUIDelegate` method before the JS. Check the server first
— an untouched `ChaserAssets` proves the request never left the window.

`Chaser/CLAUDE.md` also records several testing traps that produce convincing
false negatives.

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
- **"Commit this" means this, not everything staged.** Work sits staged in
  the index here for long stretches — the whole five-plugin restructure was
  staged and uncommitted across several sessions. `git add -A && git commit`
  would bundle it with whatever was just finished. Split by subject instead
  and use a pathspec-limited commit (`git commit -- <paths>`) so unrelated
  staged work stays where it is, and say plainly what was left out.
