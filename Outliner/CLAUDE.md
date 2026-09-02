# Outliner — native FFGL plugin for Resolume Arena (macOS)

Strokes an outline **inside** every Advanced Output slice, optionally with
tapered lines running around each slice's perimeter, optionally gated by a
sequence authored in `../Chaser/SequenceEditor/`.

Built from the [Hybrid Constructs Chaser
suite](https://hybridconstructs.com/support/chaser/plugins/) documentation
("Outliner" section). Sibling of `../Chaser/`: same "read the ScreenSetup XML
from disk, one instance covers the whole wall, mtime-gated live reload"
foundation, and the same `ChaserSequences.json`. **Read `../Chaser/CLAUDE.md`
first** for that shared foundation; this file only covers what's different.

## Why this exists next to SliceEdge

They do a visually similar thing and are still two different plugins, on
purpose. The user's own framing: *"Slice edge ... ne gleda iz te aplikacije
ven"* — SliceEdge doesn't look out of the Sequence Editor app.

| | where the geometry comes from | instances |
|---|---|---|
| `../SliceEdge/` | ray-marches the alpha channel of a clip that Slice Transform has shaped | one per slice |
| `Outliner/` | real `InputRect` vertices out of `AdvancedOutput.xml` | one for the whole wall |

**SliceEdge is not touched by this plugin and must not be.** Code was copied
out of it (`ColorParam.h`, `SharedClock.{h,cpp}`, the effect functions in the
fragment shader); nothing goes back.

## Knowing the corners is the whole architectural win

SliceEdge has to *discover* the slice outline, which is why it marches 4
directions per pixel and why its `MaxSampleDist` is capped at 48 texels — see
`../SliceEdge/CLAUDE.md` → "Performance discipline", where that march has
repeatedly been the cause of high GPU%. Outliner already has the 4 corners, so
three separately expensive things collapse into closed-form arithmetic:

1. **Distance to the boundary.** A convex quad is the intersection of 4
   half-planes, so for an interior point the distance to the boundary is
   exactly `min()` of the 4 point-to-line distances. No marching, no cap. This
   is also what delivers the documented guarantee — *"pixel accurate and
   always stroked on the inside of the slice ... you will never get bleed on
   neighboring slices"* — for free rather than as an approximation.
2. **The perimeter coordinate** the Chaser/Rainbow effects walk: nearest edge,
   project onto it, add the cumulative edge lengths, divide by the perimeter.
   **Exact for any convex quad, rotation included.** SliceEdge's
   `perimeterCoordinate()` can only approximate this and says so in its own
   comment; Chaser/Rainbow therefore look *better* here than in SliceEdge on
   rotated or non-rectangular slices.
3. **Per-slice animation offsets** (direction, Fan, Randomise) — resolved once
   per frame in C++, not per pixel.

### Winding is normalised, not assumed

Whether `v0→v1→v2→v3` runs clockwise *on screen* depends on the winding
Resolume happened to write into the XML **and** on the Y flip. The shader
computes the signed area and flips `t` when needed, so "increasing `t` means
clockwise" always holds and the documented direction rule can't silently
invert on someone else's screen setup. This is exactly the class of quiet
mirroring that already cost Chaser a full round of work (repo-root
`CLAUDE.md` → "Composition coordinates are top-left").

### Per-pixel cost discipline

`main()` is ordered deliberately: bounding-box reject (4 compares, row 3 of
the slice texture) → `PointInQuad` → `break`. **All the expensive derivation
happens once, outside the loop, for the single containing slice.** On an
80-slice wall that is N cheap rejects plus one exact derivation, not N
derivations. If GPU% is ever reported as high, check that this ordering hasn't
drifted before assuming anything architectural.

## What's different from Chaser

- **Sequence entry 0 is `All Slices`, and it means gate = 1.0.** Chaser with
  no sequence selected lights nothing; an outliner with no sequence must
  outline *everything* (the real product's `View: All`). That inverted default
  is deliberate — don't "fix" it to match Chaser. It also means
  `userSequenceIndices` is offset by one from the dropdown index.
- **No `Scaling` param.** Mask/Fill/Stretch is about how clip content maps
  into a slice; Outliner draws its own colour, so the concept doesn't apply.
  `Show Original` covers the "let the picture through" case instead.
- **The sequence gates the outline, not the slice.** Sequence/Pattern +
  Step/Echoes/Sustain/Release resolve a per-slice gate exactly as in Chaser,
  and that gate multiplies the outline's alpha. Phase/Speed/Length/Count
  animate the line independently. The two multiply — that combination is the
  whole point of this plugin and was confirmed with the user before building.
- **Randomise is a deterministic hash of the slice index**, not a real RNG.
  A saved composition must come back with the identical scatter. (`../Random/`
  has the opposite requirement and correctly uses `std::mt19937` — these are
  not the same case, don't unify them.)
- **`Speed` is a free-running rate in loops/second off `SharedClock`, added
  to `Phase`.** It is deliberately *not* a multiplier on Phase — see below.

## Moving the line: two routes, both seamless at the loop point

This was got wrong once and the fix is load-bearing, so don't undo it.

**The mistake:** `Speed` started life as a multiplier, `head = Phase * Speed`.
That has two failure modes and the user hit both within an hour:

1. With Phase static, Speed multiplies zero — *"Speed pa nič ne naredi
   sploh."* The one control that sounds like it should make things move was
   the one control that couldn't.
2. With Phase animated on the timeline, `Phase * Speed` sweeps 0..Speed. When
   the timeline snaps back to 0 the shader's `fract()` lands on a *fraction*
   of a loop instead of a whole one, so the line visibly jumps every cycle —
   for every Speed that isn't an exact integer.

**The fix:** the two routes are now independent and additive, and the shader
receives their sum in the `Phase` uniform.

- **`Phase`** — host-driven (timeline / BPM Sync / FFT). One 0..1 sweep is
  exactly one trip around the perimeter, so the snap back to 0 lands on the
  identical `fract()` value. This only holds *because* Speed no longer scales
  it.
- **`Speed`** — free-running loops/second off `SharedClock`. A clock that
  never resets cannot jump. Defaults to 0 so a purely timeline-driven setup
  behaves exactly as authored, and so adding the effect never starts moving
  on its own.

**`Fan` and `Randomise` are static spread controls, not animation sources.**
Animating either always jumps at the loop point, because each slice's offset
is a different non-integer fraction of the perimeter — there is no value of
Fan that makes an animated Fan loop cleanly. If the user reports a jump,
check what they are animating before touching anything else.

**`Speed` is redundant for a timeline-driven workflow** and the user said so:
animating Phase with Resolume's own animator already exposes a cycle duration.
It is kept because it defaults to 0 (so it costs nothing), because it is the
only route to motion with no host animation at all, and because the real
product's panel has it too. If it is ever removed, remove the free-run term,
not the Phase term.

Verified numerically rather than by eye: render the frames either side of the
loop point offscreen (see "Verifying without Resolume") and compare mean
per-pixel delta against a same-sized step elsewhere. A 0.02 step across the
loop measured 0.418 against 0.376 for a 0.02 step away from it, and ~0.84 for
0.04 steps — strictly proportional to step size, i.e. no discontinuity.

## Fan is a wall-scale control and needs a wall to be judged

The user asked what Fan is even for, having tested it on a 4-slice setup where
it does essentially nothing visible. That reaction is correct for 4 slices and
tells you nothing about the parameter. The docs say it outright — *"This
creates a very nice fluid looking result with lots of slices."*

Fan is the only control here that acts at the scale of the **whole wall**
rather than a single slice: the phase offset grows with each slice's distance
from the wall's centre, so on a real wall the motion propagates outward as a
ripple. Rendered offscreen on a synthetic 9×5 grid at one instant:

- **Fan 0** — all 45 lines sit at the identical point of their own perimeter.
  Rigid, everything-at-once, reads as mechanical.
- **Fan 1** — visible concentric rings of same-phase slices; animate Phase and
  it becomes a wave travelling out from the middle.
- **Randomise 1** — also breaks the lockstep, but with no structure at all.

The distinction worth keeping: **Randomise destroys spatial correlation, Fan
creates it.** And both differ from a sequence in that every slice stays lit —
only the line *inside* each one moves — which is what makes Fan usable when
the wall has to stay on and a chase isn't an option.

If a wall-scale parameter is ever in question again, generate a synthetic
multi-slice ScreenSetup XML (only `<Screen><layers><Slice>` with a `Name`
param and an `<InputRect>` is needed — the parser ignores everything else) and
render it offscreen. Judging one of these on the user's 4-slice test setup is
how you reach a wrong conclusion confidently.

## Parameter notes

- **`Feather` does not disappear when `Animate` is on**, unlike the real
  product. FFGL 2.x has no conditional parameter visibility; the param is
  simply inert in that mode. Don't chase this as a bug.
- **Ranges were tuned down once, after the user reported "prevelik range".**
  `Feather` is 0–64 px (was 256, which washes a 10 px stroke out entirely
  well before the slider's midpoint), and `Fan` spreads by at most *half* a
  loop (a full loop wraps back onto itself, so the top of the slider was
  indistinguishable from the bottom and all the visible change was crammed
  into the first few percent). When a control "has too much range" here, the
  question to ask is what fraction of the slider produces visible change —
  not what the number says.
- **Colors are `FF_TYPE_HUE/SATURATION/BRIGHTNESS/ALPHA`, four consecutive
  params each** — the only combination Resolume renders as its native
  single-swatch picker. See `src/ColorParam.h` (copied from SliceEdge).
- **`Show Original` off = outlines on an empty frame**, which is what makes
  them usable as a mask, and is why no separate Source bundle was built
  (confirmed with the user). `Show Original` on + `Inner Opacity` 1 +
  `Inner Color` gives solid coloured slices with outlines on top.
- **`2nd Edge`** is a concentric second stroke one gap further in: stroke,
  gap, stroke, each of width `Width`, so it is centred at `d = 2.5 * Width`.
- **`Glow` is a single-pass approximation**, same as SliceEdge: it widens the
  band's outer falloff, it is not a real blur pass. If a stronger glow is
  wanted, a real blur pass is the documented next step, not a bigger falloff
  hack.

## Deliberate verbatim copies

`src/ScreenSetupParser.{h,cpp}` and `src/SequenceFileParser.{h,cpp}` are
copied from `../Chaser/`, `src/ColorParam.h` and `src/SharedClock.{h,cpp}`
from `../SliceEdge/`, and the effect functions in `shaders/outliner.frag` from
`../SliceEdge/shaders/edge.frag`. No shared library — same confirmed choice as
Bumper/Random (see `../Bumper/CLAUDE.md` for why). **A fix to the
ScreenSetup parsing now has to be applied to four copies**, not three.

**tinyxml2 is vendored differently here**, and that is not an oversight.
`Chaser/`, `Bumper/` and `Random/` each carry it as their own git submodule;
this folder carries `vendor/tinyxml2/tinyxml2.{h,cpp}` as two plain committed
files. It is two files, so a submodule buys nothing but a clone step that can
fail, and it makes this plugin buildable from a plain zip of the folder plus
`vendor/ffgl`. Don't convert it to a submodule for consistency's sake —
consistency across the five is exactly what this repo trades away on purpose.

## Build / install / test loop

Run from **inside this folder** (its own CMake project root):

```sh
cmake -S . -B build
cmake --build build --target Outliner
cmake --build build --target install_dev
```

Same shader-reload caveat as every other plugin here: shaders are read from
disk only in `InitGL`, so **remove and re-add the effect** (or restart
Resolume) after any shader edit.

## Verifying without Resolume

The shader math was checked before the user ever opened Arena, by rendering
the real `shaders/outliner.{vert,frag}` against the real `AdvancedOutput.xml`
in an offscreen CGL context and comparing the lit rectangles to the parsed
quads numerically. That is the cheapest way to settle a "positions look
wrong" question — repo-root `CLAUDE.md` records why a screenshot beat several
rounds of reasoning, and this does the same thing without needing the user.

Worth rebuilding that harness if geometry is ever in doubt: an offscreen
`CGLCreateContext` + FBO + the same `SliceData` upload the plugin does, dumped
to raw RGBA and turned into a PNG. No Resolume, no GUI.

## Communication norms

Same as `../Chaser/CLAUDE.md` — the user writes in Slovenian, does all in-app
testing and reports back with screenshots, and prefers researched
Resolume/FFGL specifics over guesses.
