# Resolume Arena FFGL plugins

Five FFGL 2.x video effects for **Resolume Arena on macOS**, plus a companion
web app for authoring the data two of them read.

Four of the five read Resolume's **Advanced Output** slice geometry straight
off disk, so one instance of the effect knows where every slice on the wall
actually is and can address them individually. That is the whole idea: instead
of one effect per slice, you drop one effect on a clip and it drives the entire
wall.

| Plugin | What it does |
|---|---|
| **SliceEdge** | Colors and animates the alpha edge (border) of a clip shaped into a slice. Discovers the shape by ray-marching the clip's alpha, so it needs no Advanced Output at all — one instance per slice. |
| **Chaser** | Gates each slice's opacity according to a step sequence. The step is externally driven — Resolume's own BPM Sync, Timeline or FFT — so there is no internal clock to fight with. |
| **Bumper** | Chaser's foundation with a hands-on percussive transport (Next / Previous / Blast / Auto Reset) instead of an animatable Step. |
| **Random** | Chaser's foundation, periodically reshuffling a genuinely random subset of slices instead of following a sequence. |
| **Outliner** | Strokes an outline *inside* each slice, with optional tapered lines running around each perimeter. The sequence gates the outline; Phase / Length / Count animate the line on top of it. |

**SliceEdge vs Outliner** look similar on screen and are genuinely different.
SliceEdge *discovers* the slice shape by marching a clip's alpha channel;
Outliner *reads* the real corner coordinates out of the Advanced Output XML.
Knowing the corners is why Outliner's stroke and perimeter walk are exact
arithmetic rather than a march plus an approximation.

> **Naming note:** SliceEdge has an internal Effect submode called "Chaser" — a
> perimeter light-wave, unrelated to the standalone Chaser plugin.

---

## Requirements

- **macOS.** The plugins build a `.bundle` and are macOS-only by design; each
  `CMakeLists.txt` fails fast on anything else.
- **Xcode Command Line Tools** — `xcode-select --install`
- **CMake 3.21+** — `brew install cmake`
- **Resolume Arena** (Avenue has no Advanced Output, so four of the five have
  nothing to read)
- **Python 3** — only for the Sequence Editor's local server

## Building

Clone with submodules. The FFGL SDK and tinyxml2 come in that way, and a clone
without them will not configure:

```sh
git clone --recurse-submodules <this repo>
cd resolume_plugin
```

Already cloned without them:

```sh
git submodule update --init --recursive
```

Each plugin is a **fully independent CMake project** — its own `project()`
call, its own `build/`, its own `install_dev` target. Build only what you need:

```sh
cmake -S Chaser -B Chaser/build
cmake --build Chaser/build --target install_dev
```

All five:

```sh
for p in SliceEdge Chaser Bumper Random Outliner; do
    cmake -S "$p" -B "$p/build"
    cmake --build "$p/build" --target install_dev
done
```

`install_dev` **symlinks** the built bundle into
`~/Documents/Resolume/Extra Effects/` rather than copying it, so the next build
is live without reinstalling. In Resolume: *Preferences → Video I/O/Effects →
rescan effects*, or restart Arena.

Shaders are read **from disk at load time**, not embedded. Editing a `.frag`
needs no rebuild — but it does need the effect removed and re-added in Arena
(or an Arena restart), because shaders are only read once per instance load.

### Why the duplication is deliberate

Bumper, Random and Outliner each carry their **own copies** of
`ScreenSetupParser.{h,cpp}` (and `SequenceFileParser` where needed) and the
point-in-quad shader logic, copied verbatim from Chaser rather than shared
through a library. A shared "ChaserCore" was considered and rejected: these are
five plugins loaded into one host at the same time, and never being able to
break four working plugins while editing a fifth is worth more than avoiding
the copies. A fix to that logic has to be applied to each copy that needs it.

Only tooling is genuinely shared, reached through a relative `REPO_ROOT` path
from inside each plugin's own `CMakeLists.txt`:

- `vendor/ffgl/` — Resolume's official FFGL 2.x SDK (submodule)
- `cmake/Info.plist.in` — macOS bundle plist template
- `scripts/install_dev.sh` — the symlink script

There is no unifying top-level `CMakeLists.txt` and no shared `src/`.

---

## Using the plugins

Drop the effect on a **clip or layer that covers the whole composition**. The
four wall-driving plugins mask by composition coordinates, so the effect needs
to be able to see the whole canvas.

### Chaser

| Parameter | |
|---|---|
| **Project** | Which saved slice snapshot to use. `Active (editor)` follows whatever the Sequence Editor has open. |
| **Scaling** | `Mask` / `Fill` / `Stretch` — how the source image sits inside each slice. |
| **Pattern** | Built-in step patterns, for when you don't want to author a sequence. |
| **Sequence** | A sequence authored in the Sequence Editor. |
| **Step** | Which step is active. **Animate this** — BPM Sync, Timeline, FFT, an LFO. There is no internal clock. |
| **Echoes / Sustain / Release** | How many previous steps stay lit, and how they fade out. |

**Bumper** replaces Step with `Next` / `Previous` / `Blast` / `Blast Speed` /
`Auto Reset` / `Reset Delay` / `Fade Speed` — press-and-go rather than
animate-a-slider.

**Random** replaces Pattern/Sequence/Step with `Max Slices` and `Speed`: how
many slices are lit at once, and how often the set is reshuffled.

**Outliner** takes Chaser's sequence controls and adds the stroke itself —
`Width`, `Color`, `Feather`, `Glow`, `2nd Edge`, `Inner Color`/`Inner Opacity`
— plus the animated line running around each perimeter (`Animate`, `Phase`,
`Speed`, `Fan`, `Randomise`, `Length`, `Count`, `Odd/Even`, `Flip Direction`)
and the shared effects (`Effect Type`, `Symmetry`, `Cycles`, `Effect Speed`).

**SliceEdge** is the odd one out — one instance per slice, no Advanced Output.
`Edge Width`, `Offset`, `2nd Edge`, edge and inner colors, `Glow`, and an
`Effect Type` with Rotating Rays, Side To Side, Up & Down, Chaser wave and
Rainbow.

### Advanced Output: the file the plugins actually read

`Preferences/AdvancedOutput.xml` collapses to a ~220-byte pointer the moment a
*named* screen setup is loaded in Arena; the real geometry moves to
`Presets/Advanced Output/<name>.xml`. All four parsers follow that pointer. If
a plugin reports zero slices, check which file the geometry is really in.

---

## Sequence Editor

A companion web app for authoring what Chaser/Bumper/Outliner read, and for
generating LED **pixelmap test cards**.

### Install

```sh
cd Chaser/SequenceEditor
./install.sh
```

That installs two ways in, both thin wrappers around `chaser-editor` in that
folder — symlinks and a small compiled launcher, not copies, so editing the web
app takes effect immediately with no reinstall:

- a **`chaser` command** on your PATH
- **`~/Applications/Chaser Sequence Editor.app`** — a real Cocoa app with its
  own Dock icon, found by Spotlight

Nothing is installed outside your home folder except one `/usr/local/bin`
symlink, no `sudo` is needed, and autostart is opt-in.

Uninstall with `./install.sh --uninstall`. The editor folder itself is left
alone.

### Running it

```
chaser                 start (if needed) and open the editor window
chaser open            open another window
chaser serve           start the server only, without a window
chaser status          show whether it's running
chaser stop            stop the server
chaser restart         stop, then start and open
chaser autostart on    start the server automatically at login
chaser autostart off   stop starting it at login
```

Port 8765 by default; override with `CHASER_EDITOR_PORT`.

> The first launch after a rebuild can take up to a minute while macOS
> Gatekeeper assesses the freshly compiled binary. That is one-time per
> rebuild, not a hang.

### Sequence mode

Click **Refresh** to pull the current slices out of Advanced Output, then click
slices in order to build a sequence. Sequences are saved to
`ChaserSequences.json`, which is the file the plugins read.

Hand-authored sequences also store **position anchors** — where on the wall
each clicked slice was at the time — so moving slices in Arena can re-resolve
every step to the slice nearest its original place instead of chasing stale
names. Refresh offers this, and the `⟳` button runs it on demand. It is
legitimately a no-op when slices only nudged and none swapped places.

### Pixelmap mode

Draws every slice as an LED test card and exports the lot as a PNG, for Input
(composition-sized) or Output (one file per screen). Files go to
`~/Documents/Resolume Arena/Pixelmaps` unless you set another folder.

Select slices on the canvas — click, ⇧-click, or drag a lasso — and edit them
in the inspector on the right. With nothing selected you are editing the
**defaults**, which every slice inherits; a slice only stores the values that
differ from them, and the `⟲` next to a row appears exactly when that row has
its own value and clears it.

A few things worth knowing, because they are not what the numbers look like:

- **Panel Size X/Y is one panel in pixels**, not a count of panels.
- **Panel Grid → Fit to Slice** (the default) treats Size X/Y as a *target*,
  takes the nearest whole number of panels and divides the slice by it, so no
  cell is a clipped sliver. `Exact Pixels` keeps the size and leaves the
  offcut.
- **Sizes are percentages of the slice's shorter side**, not pixels, so one
  setting is right across a wall of differently sized slices.
- **Everything sharing a position stacks** into one block instead of piling up.
  At a centre position the **logo owns the anchor** — it sits on the slice's
  centre and does not move as labels are switched on and off.
- **Auto Color** spreads Color A's hue evenly across the slices, so each card
  is identifiable by colour alone from a distance.
- **Circle** is inscribed in the slice and so is stretched with it. **Inner
  Circle** stays a true circle — which is the one that tells you the output is
  being stretched.
- **Power and weight are per m² of LED**, the way panel datasheets quote them.

Drag a `.png`/`.jpg` anywhere on the window to set it as the logo, or use the
`…` button. Logos live in one shared `ChaserAssets/` folder, so the default
logo applies to every project.

---

## Repository layout

```
SliceEdge/   Chaser/   Bumper/   Random/   Outliner/    five standalone projects
  src/  shaders/  CMakeLists.txt  CLAUDE.md              each self-contained
Chaser/SequenceEditor/                                   the companion web app
vendor/ffgl/                                             FFGL SDK (submodule)
cmake/Info.plist.in   scripts/install_dev.sh             shared tooling
```

Each plugin folder has its own `CLAUDE.md` with the reasoning behind its
implementation — including the traps that cost real time to find. `Chaser/CLAUDE.md`
is the longest and covers the Sequence Editor and pixelmap in detail.
