# Slice Edge — native FFGL plugin for Resolume Arena (macOS)

Replaces a leaky Resolume Wire-based commercial plugin (no source available,
only compiled `.cwired` exports). This is a from-scratch native FFGL 2.x
C++/OpenGL plugin, giving full control over the GL lifecycle to avoid the
memory-leak class of bug Wire's node-graph runtime was prone to.

This folder is a **standalone CMake project**, one of two independent
plugins in the parent repo (see `../CLAUDE.md` for the repo-level layout).
It shares only the repo-root FFGL SDK/tooling with the sibling `../Chaser/`
plugin, never source code — editing one plugin cannot affect the other.
**Naming note**: this plugin has its own internal `Effect` submode literally
named "Chaser" (a perimeter light-wave around the slice edge, `edge.frag`)
— that is unrelated to the separate top-level `Chaser` plugin next door.

**Don't confuse this with `../Outliner/`.** Outliner draws a visually similar
border and carries ports of this plugin's `Effect` set, but it is a separate
plugin with a different architecture: it reads the real `InputRect` corners
out of the Advanced Output XML (one instance covers the whole wall, and the
stroke/perimeter math is exact closed-form arithmetic), where SliceEdge
discovers the shape by ray-marching a clip's alpha channel (one instance per
slice). Code was copied *out* of here into Outliner (`ColorParam.h`,
`SharedClock.{h,cpp}`, the effect functions in `edge.frag`); **nothing goes
back** — the user has explicitly asked to leave SliceEdge alone. If a fix is
wanted in both, apply it to each copy on purpose.

## What it does

Colors/animates the alpha edge of a clip that has been shaped into a slice.
**One SliceEdge instance = one slice.** Intended workflow:

1. Put a native Resolume **Slice Transform** effect on a (blank or solid
   color) clip, dragging the desired Advanced Output Slice onto it. This
   gives that clip's own alpha channel a real boundary shaped exactly like
   the slice (rect or polygon), live-updating if the slice geometry changes.
2. Add **SliceEdge** after it. SliceEdge detects that alpha boundary by
   ray-marching the alpha channel — it has no geometry parameters of its own.
3. Multiple slices = multiple clips, each with its own Slice
   Transform + SliceEdge pair, typically stacked on one layer reserved for
   this.
4. For cross-layer masking (projecting other clips only through the slice
   shape), use Resolume's **native Mask Layer** feature (Mask Mode: One
   Below / All Below) on top — no plugin code involved.

The user's primary use case is as a mask (per their explicit statement:
"vecinoma bom uporablal to kot masko" — mostly used as a mask). Animated
edge effects are secondary/nice-to-have, not the main draw.

Two earlier architectures were tried and abandoned before this one — see
"Architecture history" below before proposing geometry-related changes.

## Build / install / test loop

```sh
cmake -S . -B build
cmake --build build --target SliceEdge
cmake --build build --target install_dev   # symlinks bundle into Extra Effects
```

`install_dev` symlinks the built `.bundle` into
`~/Documents/Resolume/Extra Effects/SliceEdge.bundle`.

**Shaders load from disk at `InitGL`** (`SLICEEDGE_SHADER_DIR`, see
`CMakeLists.txt`), not compiled-in strings — this is intentional for a fast
dev loop. But InitGL only runs once per effect instance load, so **every
shader change requires the user to remove and re-add the SliceEdge effect in
Resolume (or restart Resolume)** to pick it up. Always say this after a
shader edit — a rebuild alone is not enough for the user to see the change.

I cannot drive the Resolume GUI myself. The user does all in-app testing
(often with screenshots) and reports back — treat their description/screenshot
of on-screen behavior as ground truth over my own reasoning about the shader.

## Architecture history (don't re-propose these)

1. **Alpha-edge on unshaped clips** (abandoned) — a fully opaque clip has no
   alpha edge at all; "edge not found" sentinel painted the whole frame white
   at certain Offset values.
2. **Manual 4-rectangle slots** (abandoned) — user wanted to literally drag in
   existing Advanced Output Slices; confirmed impossible (no FFGL or Resolume
   REST API exposes Advanced Output Slice geometry). Manual X/Y/W/H slots hit
   real masking bugs (edge gated by the clip's own alpha, so it vanished
   entirely on Blank clips, which are alpha=0 everywhere).
3. **Current: Slice Transform + alpha-edge detection, one instance per slice**
   — user's own idea. Confirmed via Resolume docs that Slice Transform is a
   real native feature. This is adopted for good; don't propose reverting to
   manual geometry params.

## Key implementation details

- **Params are FFGL `FF_TYPE_HUE/SATURATION/BRIGHTNESS/ALPHA`, not
  RED/GREEN/BLUE/ALPHA.** Only 4 consecutive HSB+A params render Resolume's
  native single-swatch color picker (Pick/HSB/RGB/Palette tabs); RGBA renders
  as four separate plain sliders. See `src/ColorParam.h`. All colors are
  stored/get/set as HSBA and converted to RGB in `ProcessOpenGL` via
  `ffglex::HSVtoRGB` before being sent to the shader.
- All FFGL params are get/set as normalized `[0,1]` floats regardless of
  type. `SetParamRange` only affects host display — the plugin does its own
  `Normalize`/`Denormalize` against real-world units (pixels, degrees, etc).
- **Cross-instance animation sync** goes through `SharedClock.h/.cpp`: a
  function-local static `std::chrono::steady_clock` baseline shared
  automatically by every instance of the same loaded bundle in-process (no
  explicit inter-instance messaging). This is what makes Rotating
  Rays/Side-to-Side/Up&Down/Chaser/Rainbow stay phase-locked across multiple
  slice instances.
- **Rotating Rays / Side To Side / Up & Down** compute their coordinate from
  the fragment's *absolute composition pixel position*
  (`pixelPos = uv * CanvasSizePx`), not a per-slice-normalized coordinate —
  this is what makes the pattern read as one continuous sweep across every
  slice on every layer regardless of where each slice sits or what shape it
  is.
- **Every non-None Effect is masked to the edge band only.** It replaces
  what color the border draws with; it never fills the slice's interior.
  (Early version filled the whole interior — user corrected this with
  screenshots: "border od slica [je] njihova maska in samo tam so te
  efekti".)
- **Chaser/Rainbow perimeter walk**: `alphaEdgeDistance` in
  `shaders/common.glsl` marches 4 cardinal directions (not 8 — diagonals were
  cut for perf, see below) and returns each directional distance via `out`
  params. `perimeterCoordinate()` in `edge.frag` reconstructs a live local
  bounding box from those 4 distances (for an axis-aligned rectangle,
  `distLeft + distRight` is exactly its width) and walks the 4 sides
  proportionally to get a 0..1 perimeter coordinate. This is exact for
  axis-aligned rectangles, degrades gracefully (not exactly) for
  non-rectangular slices, and is shared by both Chaser and Rainbow so neither
  re-marches what the edge band already computed.
- **Blend Mode was tried and explicitly rejected by the user** — they use
  Resolume's own per-layer Blend Mode instead and asked for the internal
  param to be removed ("Daj to stran"). Don't re-add it.
- **Pulse/Strobe was explicitly rejected** ("Strobe oz pulse NE naredi") —
  don't implement it even though it was in the original effect list.
- **Glow is a single-pass approximation**, not a true multi-pass Gaussian
  blur: it just widens the edge band's outer smoothstep falloff distance. No
  extra FBOs/render passes. If the user wants a stronger/softer glow than
  this can deliver, a real blur pass is the documented next step, not a
  bigger falloff hack.

## Performance discipline (recurring theme — user is GPU-sensitive)

The user has repeatedly flagged high GPU% and asked for thorough
investigation, not guesses. Fixes applied so far, roughly in order:

1. `marchToCrossing` now does a single far-sample pre-check before looping,
   so pixels far from any edge (the majority of a frame) skip the stepped
   search entirely instead of always walking the full `maxDist`.
2. Step size doubled to 2 texels with a midpoint refinement sample, halving
   fetches while keeping sub-texel accuracy.
3. `sampleAlphaOrZero` treats anywhere outside `[0, MaxUV]` as alpha 0 —
   needed for correctness (GL's clamp-to-edge otherwise makes a slice edge
   that coincides with the canvas edge undetectable), but this correctness
   fix made more pixels near canvas edges trigger the real search, which
   raised GPU again.
4. `alphaEdgeDistance` reduced from 8 directions (4 cardinal + 4 diagonal) to
   4 cardinal-only, halving cost. Accepted minor accuracy loss at corners of
   rotated/non-rectangular slices, since axis-aligned rectangles (the
   dominant real case, being Slice Transform output) lose nothing.
5. Chaser/Rainbow reuse `alphaEdgeDistance`'s 4 out-params instead of
   independently re-marching the same 4 directions — this had been silently
   doubling cost whenever Chaser or Rainbow was active.

When the user reports high GPU again: read `shaders/common.glsl` and
`shaders/edge.frag` for **new** redundant per-pixel work before assuming it's
architecturally unavoidable — this has been the actual cause every time so
far. `MaxSampleDist` is capped at 48 texels regardless of Edge Width/Offset
range (see `ProcessOpenGL`) specifically to bound worst-case march cost.

`powermetrics` requires `sudo` on this machine — don't run it without
explicit user consent. Resolume's own GPU% readout plus asking the user for
composition resolution/instance count has been the working substitute.

## Communication norms for this project

- The user writes in Slovenian; respond in whatever language they use.
- The user does the actual in-Resolume testing and reports back with
  screenshots — after any shader/param change, tell them to reload the
  effect (remove/re-add, or restart Resolume) and ask them to test and
  report back. Don't claim a fix works until they confirm.
- Prefer researching Resolume/FFGL-specific behavior (WebSearch/WebFetch:
  Resolume forums, resolume.com/support docs) over guessing when the
  question is host-specific (e.g. which FFGL param types get native widgets,
  whether a feature like Slice Transform actually exists and does what's
  claimed).
- Commit with detailed messages explaining the *why* behind shader/behavior
  changes (see `git log` for the established style) — future debugging in
  this shader-heavy codebase leans on commit messages more than comments.
