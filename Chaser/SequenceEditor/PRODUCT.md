# Product

<!-- impeccable:product-schema 1 -->

> **Scope.** This file covers **only the Chaser Sequence Editor** (`Chaser/SequenceEditor/`).
> The rest of the repository is a set of native FFGL plugins for Resolume Arena with no
> web UI; nothing here applies to them.
>
> **Provenance.** Written without an interview: the editor was redesigned by a sub-agent
> working from the owner's brief ("močno preoblikovanje … just do it, I'll test tomorrow").
> Facts below come from that brief, `Chaser/CLAUDE.md` and the code. Lines marked
> *(inferred)* are the agent's reading of the brief, not something the owner confirmed.

## Platform

web

## Users

One operator, the owner: a VJ / LED-wall technician (Slovenian; UI copy is English).
Two scenes:

- **Prep at a desk** — afternoons, long sessions, building sequences and test cards for
  an upcoming show.
- **On site, before and while doors open** — dark venue, laptop on a table or road case,
  trackpad, time pressure, glancing at the screen from arm's length with Resolume
  full-screen beside it. Every edit can be live on a ~30 m LED wall.

## Product Purpose

A companion tool to the repo's FFGL plugins (Chaser, Bumper, Outliner, Tiler…). It
exists because typing slice names into a plugin parameter does not scale to an
~80-slice wall. Jobs:

1. Pick a wall (project) and pull its slice layout from Resolume's Advanced Output (live,
   or a saved screen-setup preset).
2. Author chase sequences by clicking / painting slices into steps; preview them at a BPM
   with the plugin's own Echoes / Sustain / Release envelope.
3. Hide slices (removes them from every plugin).
4. Control what Resolume is playing: **Live** (every edit reaches the plugins within
   ~300 ms, the default) vs **Hold** (edits autosave but the plugin files stay put) +
   **Publish**. Hold is a setting (Settings > *Hold edits until Publish*); the owner
   almost always works Live.
5. **Pixelmap** mode: design LED test cards per slice and export PNGs (Input map, or one
   per output screen).

Success: the operator can make and audition a change during a show without ever being
unsure whether the wall is affected.

## Positioning

Not a general pixel-mapping suite. It reads the real `InputRect`/`OutputRect` geometry out
of Resolume's own XML and writes the one flat JSON file the plugins already watch, so
there is no IPC, no plugin-side UI and nothing to configure inside Resolume.

## Operating Context

- Runs as a macOS WKWebView app (`~/Applications/Chaser Sequence Editor.app`, launched by
  the `chaser` command) and in any browser, at `http://localhost:8765`, served by a
  stdlib-only `server.py`.
- Often offline at a venue.
- Resolume runs full-screen next to it; the LED wall is the real output.
- Keyboard-heavy on the step bar (`←/→`, `1–9`, `Space`, `⌘Z`, `⌘D`, `Delete`, `+`).

## Capabilities and Constraints

- Vanilla HTML/CSS/JS, no build step, no frameworks, no network fonts (system fonts or
  files vendored into `static/`).
- Every element ID the JS binds must keep working; `scratchpad/pmtest/regress.js`
  exercises the real scripts against a DOM stub.
- `saveState()`'s never-loaded guard and the server's 409 are load-bearing — they exist
  because the editor once wiped the owner's work. Never weakened.
- The Pixelmap card renderer (`drawPixelmap` in `pixelmap.js`) defines the exported PNG;
  its output must not change. `SLICE_DEFAULTS` is the owner's own working setup.
- WKWebView: all four `WKUIDelegate` methods stay; file drops are swallowed at window
  level; dialogs are in-page (`dialog.js`) with native semantics.
- Terminology: *project* (a wall), *slice*, *sequence*, *step*, *Live / Hold / Publish*,
  *Pixelmap*, *Input / Output map*, *defaults* vs *selection* overrides.

## Brand Commitments

No logo or brand of its own. **The editor is drawn in Resolume Arena's own design language**
(the owner's request: "so it sits next to Arena as if it were part of it"): Arena's palette,
Noto Sans, its header bars, segmented option rows and mint "on" colour. It replaced an
earlier self-invented "venue wayfinding" look. Tone: a precise show-control instrument —
calm, dense, legible, night-safe.

## Evidence on Hand

Real project data lives in `~/Documents/Resolume Arena/Preferences/ChaserProjects.json`
(projects such as HalaTivoli with 18 slices and a 17-step sequence). It is live show data:
verification always runs against a copy under a scratch `HOME`, never the real files.

## Product Principles

1. **The wall's state is never ambiguous.** The status line always names which project
   Resolume plays and whether edits reach it; Hold puts an amber chip and Publish in the
   toolbar, and a failed save or a Hold that does not hold is a red chip there. Live, the
   normal case, asks for no attention.
2. **Nothing destructive happens by accident.** Hiding, clearing and deleting stay
   deliberate, confirmable and undoable.
3. **Readable at arm's length in the dark.** *(inferred)* Low-luminance chrome, nothing
   that glares, state carried by shape and words as well as colour.
4. **The canvas is the work.** Chrome stays out of the wall's way.

## Accessibility & Inclusion

*(inferred)* Keyboard operable throughout; visible focus; state never by colour alone;
text large enough for a glance from arm's length; respects `prefers-reduced-motion`.
