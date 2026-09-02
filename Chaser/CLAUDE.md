# Chaser — native FFGL plugin for Resolume Arena (macOS)

A from-scratch, much simpler DIY reimplementation of the idea behind the
commercial [Chaser plugin by Hybrid Constructs](https://hybridconstructs.com/support/chaser/):
turn a wall of Resolume Advanced Output slices into a step-sequenced
chase/flicker light show. Built independently rather than bought because the
commercial tool (a full standalone desktop app with Canvas/Factory/
Envelopes/Views) is more than needed here.

This folder is a **standalone CMake project**, one of four independent
plugins in the parent repo (see `../CLAUDE.md` for the repo-level layout).
It shares only the repo-root FFGL SDK/tooling with its siblings
(`../SliceEdge/`, `../Bumper/`, `../Random/`), never source code — editing
one plugin cannot affect another. `../Bumper/` and `../Random/` are built
directly on top of this plugin's architecture (verbatim copies of
`ScreenSetupParser`/shader, see their own `CLAUDE.md`), so a bug fix here
likely needs to be applied there too. Unlike SliceEdge, Chaser has **no
internal clock at all** (no `SharedClock.h/.cpp` here) — see "Step is
externally driven" below for why that's no longer needed.

## Architecture history (don't re-propose these)

1. **v1, abandoned: "one instance per slice", manual Slot Index/Total
   Slots** — mirrored SliceEdge's "no live API exposes Advanced Output Slice
   geometry" precedent too literally. Built, tested, and rejected by the
   user for not matching the real product's workflow at all.
2. **Current: reads the real ScreenSetup XML straight from disk.** The "no
   API" conclusion only ever applied to a *live query API* — confirmed
   impossible for that reason (see `../SliceEdge/CLAUDE.md`). Reading the
   **saved preset file** Resolume itself continuously keeps up to date on
   disk (`~/Documents/Resolume Arena/Preferences/AdvancedOutput.xml`) is
   fully information-equivalent and was never actually impossible — this is
   exactly how the real Hybrid Constructs product works too (confirmed via
   its own docs: "File > New: Chaser will find the current Advanced Output
   setup file and load it in"). Adopted for good; don't propose reverting to
   manual per-instance Slot Index.
3. **v2→v3: replaced internal Speed/Reverse/Fade Time with an externally-
   driven Step param + Echoes/Sustain/Release.** v2 computed the current
   step from `GetSharedClockSeconds() * Speed`, i.e. its own internal clock
   — a leftover habit from SliceEdge, where that was needed for
   cross-instance phase-lock (many SliceEdge instances, one per slice).
   Chaser only ever has **one instance per wall**, so there was never
   actually a cross-instance sync problem to solve here. The user compared
   it directly against the real product's own panel (screenshot: Blend
   Mode/Opacity/Scaling/Sequence/Step/Echoes/Sustain/Release) and asked for
   `Step` to be a plain animatable parameter they drive via Resolume's own
   BPM Sync/Timeline/FFT — exactly how the real plugin works. Adopted for
   good: `Speed`, `Reverse`, and `Fade Time` are gone; don't re-add an
   internal clock to Chaser.
4. **Removed the `Screensetup Path` and `Sequence File Path` text params
   entirely** (they still resolve internally, just never as a user-facing
   param). The real product's own plugin panel has no such fields at all —
   its desktop app owns that connection invisibly. Exposing them as text
   params, even optional/empty-means-default ones, read to the user as
   "I must fill this in," the opposite of automatic — asked and confirmed
   after the user hit this confusion directly. `ResolveScreensetupPath`/
   `ResolveSequenceFilePath` now unconditionally return the one standard
   path; don't re-add an override param without being asked.
5. **Stripped to a pure sequence player with a flat panel.** The user
   compared the panel against the real product's side by side and asked for
   exactly its layout. Two changes:
   - **No `SetParamGroup` calls anywhere.** Groups render in Resolume as
     collapsed sections you must click open before any control is visible
     ("ne bo treba vedno klikati une dropdowne da se mi prikazejo
     nastavitve"). The real product's panel is one flat list. Don't
     reintroduce groups.
   - **Removed every param the real product doesn't have**: the whole
     algorithmic Pattern family (`Sequence Source`, `Pattern`, `Steps`,
     `Width`, `Random Seed`, `Custom Pattern`), plus `Screen Filter`,
     `Sort Direction`, `On Opacity`, `Off Opacity`. The complete visible
     set is now exactly `Project, Scaling, Pattern, Sequence, Step, Echoes,
     Sustain, Release` — Blend Mode and Opacity come from Resolume itself.
     (`Pattern` and `Project` were both added later; see their own sections.)
     Chaser is
     now purely a player for sequences authored in the editor app, which is
     what the real product is ("a basic player for the chases you've
     created in its namesake app"). With Pattern gone there is also no
     meaningful slice *order*, so slices are used in file order and the
     sort was dropped too.
   Filtering to a subset of slices is the one capability this lost; the
   real product does it with app-authored named "Views", which is the
   correct way to bring it back — ask before building it.

## What it does

**One Chaser instance now covers the WHOLE wall** (or a filtered subset),
not one slice. Place a single Chaser effect on your content layer; it reads
every real slice's name and rectangle from the XML and gates that layer's
opacity per-slice, per a step sequence. Two ways to define *which slices are
active on which step* (`Sequence Source`):

- **Pattern** (algorithmic, no extra tool needed): Forward/Backward/Bounce/
  Alternate/Random/All On/All Off/Custom, reusing `Sort Direction`
  (Horizontal/Vertical, sorts slices by their rect center) as the implicit
  slot order — replaces the old manual Slot Index/Total Slots entirely.
  `Custom Pattern` references real **slice names**, not indices, e.g.
  `"Slice 1 left,Desno|Slice 1"`.
- **Sequence File**: reads a JSON sequence authored visually in
  `Chaser/SequenceEditor/` (a small local web app — see below), auto-reloaded
  live whenever the file changes. `Sequence` itself is a **dynamically
  populated dropdown** (`SetParamElements` called again at runtime with
  `raiseEvent=true` whenever the file's sequence names change — see
  `UpdateSequenceDropdownIfChanged`), not a free-text field, mirroring the
  real product's own "each sequence shows up as a button/dropdown."

Both modes feed the exact same **Step is externally driven** playback engine
below — only the *source* of "is slice X active on step N" differs.

### Step is externally driven (no internal clock)

`Step` is a plain `FF_TYPE_STANDARD` param, like the real product's own Step
control: **you** (or Resolume's native BPM Sync/Timeline/FFT automation
bound to that parameter) decide which step is current — the plugin has no
Speed/clock of its own. Normalized `Step` (0..1) denormalizes each frame
against the *current* effective step count (`step * effectiveStepCount`,
wrapped), so animating Step through its full 0→1 range with BPM Sync plays
exactly one full pass through whatever sequence/pattern is active — however
many steps that has, without a fixed range to keep in sync.

`Echoes`/`Sustain`/`Release` reproduce the real product's fade envelope:
for each slice, look back up to `1 + Echoes` steps from the current one for
the most recent step where it was active; that hit's age (0 at the instant
of activation, 1 at the end of its `1+Echoes`-step window) is mapped through
Sustain (held at On Opacity) then a linear fade to Off Opacity by Release —
default `Sustain=0.2, Release=0.8, Echoes=0` reproduces the documented
real-product default ("100% for 20%, fade over the next 60%, off for the
last 20%"), and `Echoes > 0` stretches that same envelope shape across a
longer multi-step window, exactly matching "each step will remain visible
for N steps instead of 1."

## `Chaser/SequenceEditor/` — companion sequence-building web app

Built because typing slice names into a text field doesn't scale past a
handful of steps on a real ~80-slice wall, and the user explicitly asked for
"lahko videl layout in kaj poklikal" (see a real layout and click things).

- **Python standard library only** (`http.server`, `xml.etree.ElementTree`,
  `json`) — no `pip install`. `python3 Chaser/SequenceEditor/server.py` still
  works, but the normal way to start it is `chaser` / the app bundle — see
  "Launching the editor" below.
- Reads the same `AdvancedOutput.xml`, renders every real slice as a
  clickable rectangle scaled to fit a `<canvas>` (own independent Python
  re-implementation of the XML tag-walk in `src/ScreenSetupParser.cpp` —
  different language/process, deliberately not shared code).
- Click a slice to toggle it for the currently-selected step; step bar at
  the bottom (+/- to add/remove steps); sidebar list of the sequences you
  built, with create/rename/delete.
- Auto-saves (debounced ~300ms) via an **atomic** write (`.tmp` +
  `os.replace`), so the FFGL plugin — which polls `ChaserSequences.json`'s
  mtime every frame — never reads a half-written file mid-save.
- Fully decoupled from the FFGL plugin at runtime: no socket/IPC, the
  plugin only ever reads the JSON file from disk and works fine whether the
  server is running or not.
- Deliberately **not** included (real product has these, this doesn't):
  Factory (auto grid-generator), Envelopes (bezier fade curves), Views
  (slice subsets), Fill/Stretch scaling modes (this only implements "Mask" —
  gate already-positioned content, never re-project the whole clip into each
  slice's own rect).
- **Pixelmap export and lasso multi-select used to be on that list and are
  now built** — see "Pixelmap mode" below. They live entirely in the editor;
  no FFGL code was involved.

## Two files: projects (editor) vs. sequences (plugins)

The editor owns `ChaserProjects.json`; the plugins own `ChaserSequences.json`.
Both live next to `AdvancedOutput.xml`. The second is **derived** from the
first on every save and is the only one any C++ ever reads.

```
ChaserProjects.json          ChaserSequences.json  (unchanged shape)
{ activeProject, projects:[  { sequences: [
  { name,                        {name, steps, generated:true} x8,  <- always first
    slices:[...snapshot...],     {name, steps} ...                  <- yours
    capturedAt, capturedMtime,  ],
    sequences:[...yours...],    hiddenSlices:[...] }
    hiddenSlices:[...] } ] }
```

**No FFGL code changed for any of this, and none needs to.**
`SequenceFileParser.cpp` already skips object keys it doesn't recognise
(`ParseSequenceObject`'s `else` branch, and the same at top level), so the
`"generated"` tag rides along invisibly in all three copies of the parser.
Resist any urge to teach the plugins about projects — the plugin staying a
dumb player of one flat list is what keeps this cheap.

### `saveState()` refuses to write a state that was never loaded

**This destroyed the user's real work once. Don't remove the guard.**

Chain of events, all three links necessary:

1. `pixelmap.js` and `inspector.js` were split out of `app.js`, and the
   server's static table was built at **import** time — so a server process
   that had been running since before the split 404'd both new scripts.
2. `newPixelmapState` was therefore undefined, `loadState()` threw partway
   through, and `state.projects` was left `[]`. The window looked merely
   *empty*: no projects, no slices, nothing to suggest a load failure.
3. The `+ New` handler begins with `await saveState()`. That wrote
   `{projects: []}` over `ChaserProjects.json` **and** the derived
   `ChaserSequences.json`. Three projects and every hand-built sequence,
   gone in one click. Both files went to 43 bytes.

Two fixes, both load-bearing:

- **`saveState()` is gated on `stateLoaded`**, which is set only after
  `loadState()` returns, plus a `state.projects.length === 0` check.
  `state.projects` is never legitimately empty — `loadState()` always
  produces at least one and deleting the last project is refused — so zero
  always means "not loaded". A failure has to stay a failure and must never
  turn itself into a destructive save. **Exactly the same class of bug as
  "Hide all" silently wiping the sequences** (see "Hidden slices" below);
  that is twice now, so treat any new write path with the same suspicion.
- **`init()` checks its dependencies first** (`missingDependency()`) and says
  so on screen and in an alert rather than dying inside `loadState()`.
- **The server refuses it too**, with a 409, when the incoming project list is
  empty and a non-empty one is already on disk. Found by testing the client
  guard: the client no longer sends it, but the server would still have taken
  it. Two locks on the same door, because the cost of being wrong is somebody's
  whole show.

`scratchpad/pmtest/regress.js` runs the real `app.js` against a DOM stub with
`pixelmap.js` deliberately absent and asserts that no `/api/state` POST
happens, while the healthy path still saves all its projects. Against the
pre-fix code it reports `wrote projects=[]` — i.e. it reproduces the wipe.
Rebuild it before touching `saveState()`.

### Static files are resolved per request, not from a table

`resolve_static()` serves anything in `static/` with a whitelisted extension
(basename only, so nothing can walk out of the folder). It replaced a
hand-written `{path: filename}` dict, which was a trap: *editing* a file under
`static/` took effect on the next page reload, but *adding* one also needed
the Python process restarted, because the dict was built at import time. That
asymmetry is what caused the wipe above, and nothing in the UI could have
explained it. Adding a static file must never need a server restart again.

### Picking a project from inside the plugin

Asked for because several projects means several walls, and one composition
can have instances driving different ones. **The plugins still do not know
what a project is** — the rule in the box above stands. What changed is only
*which file* an instance reads.

The editor writes, on every save:

```
ChaserSequences.json              whichever project is open  (unchanged)
ChaserSequences - <name>.json     one per project, same shape exactly
```

Each plugin gets a `Project` dropdown whose entry 0 is **`Active (editor)`** =
plain `ChaserSequences.json`, i.e. precisely what every instance did before —
so an untouched dropdown changes nothing. `SequenceFileParser.cpp`'s actual
parser is untouched; the new helpers next to it (`ListSequenceProjects`,
`SequenceFilePathForProject`, `SequenceDirStamp`) only locate files, and they
live there because that file is already copied verbatim into all four plugins,
which keeps the per-plugin change down to one dropdown.

Details that matter:

- **The selection is stored by NAME, not index.** `selectedProjectName` is
  authoritative and `projectIndex` is re-derived whenever the list changes —
  same rule the Sequence dropdown already follows. Storing the index alone
  would silently repoint an instance at a *different wall* the moment a
  project was added above it alphabetically.
- **A project that disappears falls back to `Active (editor)`**, logged, not
  to whatever now sits at that index.
- **The list is gated on the Preferences directory's mtime**, which moves when
  a file is added or removed. Re-listing a directory every frame would be
  real per-frame I/O for something that changes twice a day.
- **`ResolveSequenceFilePath()` is no longer static.** The existing reload
  already reparses when the resolved path differs from the last one, so
  switching project takes effect within a frame with no new machinery.
- **Applied to all four plugins**, `Random` included: it reads this file only
  for `hiddenSlices`, but a hidden list belongs to a project, so without the
  dropdown it would hide the wrong slices on any project but the open one.
- **Deleting a project deletes its derived file.** Safe because it is derived
  from `ChaserProjects.json` and deleting a project is already an explicit,
  confirmed act — and leaving it would keep offering a dead project in every
  plugin's dropdown. `write_per_project_sequences()` refuses to prune on an
  *empty* project list, though: a save that arrives broken must not turn into
  a delete (see the `saveState()` note above for why that is not theoretical).
- **Project names are sanitised into file names** (`/ \ : * ? " < > |` → `-`),
  and a collision after sanitising skips rather than overwrites.

#### Only ticked projects are offered

Resolume draws an option parameter as a **row of segments while they fit** and
only falls back to a dropdown when they don't — `Pattern` (9 entries) renders
as a dropdown, `Project` (6) and `Scaling` (3) as segments, in the same panel.
The threshold isn't documented anywhere, and the 4–7 range is precisely where
the row becomes unreadable slivers. Reported by the user with a screenshot.

The fix is not to fight the layout but to keep the list short: each project has
an **`exposeToPlugins`** flag (the "In plugins" tick in the project toolbar),
and only ticked projects get a `ChaserSequences - <name>.json`. An archive of
finished walls no longer clutters the panel, and the tick is fully reversible —
unticking deletes only the derived file, never the project.

- **Absent flag = exposed.** Projects saved before this existed behave exactly
  as they did; opting *out* is the new capability, so the default has to be the
  old behaviour.
- **Zero ticked is legitimate** and leaves the dropdown at just
  `Active (editor)`. That is why `write_per_project_sequences()` takes a
  separate `healthy` flag instead of treating "empty list" as "something broke"
  — the two look identical on the wire and mean opposite things.
- The project dropdown in the editor prefixes each entry with `◉`/`○`, reusing
  the slice list's visibility language, so the state of every project is
  visible without opening each one.

Alternatives considered and rejected: folding the project into the `Sequence`
dropdown with `AddElementSeparator()` groups (real SDK feature, but it makes
`Pattern` implicitly follow whatever project `Sequence` picked — a hidden
coupling between two controls), and a free-text project field (readable at any
count, but you have to know the name to type it).

**Parameter indices shifted again.** `Project` is index 0 in all four plugins,
so everything moved up one — an instance in an older composition comes back
one slot out of place and needs setting once. The user chose this over
appending `Project` to the bottom of the panel; it is the same trade already
made when `Pattern` was added.

### Projects

One project = one wall: its own **snapshot** of the slice layout, its own
sequences, its own hidden-slice list. Asked for because the user runs several
Arena compositions, each with a different Advanced Output.

The layout is snapshotted rather than read live precisely so you can work on
project B while Arena has project A loaded. Switching project rewrites
`ChaserSequences.json`, so Resolume follows immediately (mtime poll).

Note Arena's own model, which is why it works this way: the screen setup is
**global** (`Preferences/AdvancedOutput.xml`) and is *not* stored in the
`.avc` composition — verified by grepping real composition files for
`ScreenSetup`/`InputRect`: zero hits. So "which project am I on" is not
something Resolume can tell us; the editor has to hold it.

### `AdvancedOutput.xml` is not always the geometry — follow `presetFile`

**This one silently blinds every plugin, so read it before touching any XML
path handling.** The moment you load a *named* screen setup in Arena,
`Preferences/AdvancedOutput.xml` collapses from ~17 KB of slices to a
~220-byte pointer:

```xml
<ScreenSetup name="ScreenSetup" presetFile="Test slices">
  <versionInfo .../>
</ScreenSetup>
```

No `<screens>`, no geometry — that now lives in
`Presets/Advanced Output/Test slices.xml`. Everything reading the old
assumption ("AdvancedOutput.xml holds the slices") sees **zero slices**, which
in Resolume looks exactly like the plugin being broken. It was: found only
because the user saved their first screen setup preset and the editor said
"has no slices" for a setup that visibly had four.

Three shapes now have to be handled, in both the C++ and the Python parser:

| File | Root | Geometry |
|---|---|---|
| `Preferences/AdvancedOutput.xml`, unsaved setup | `<ScreenSetup>` | inline `<screens>` |
| `Preferences/AdvancedOutput.xml`, named setup loaded | `<ScreenSetup presetFile="…">` | **elsewhere** |
| `Presets/Advanced Output/<name>.xml` | `<XmlState><ScreenSetup>` | inline `<screens>` |

Rules both implementations follow:

- Find `ScreenSetup` **wherever it is** rather than assuming it's the root —
  presets wrap it in an `<XmlState name="…">` envelope.
- Follow `presetFile` **only when this file has no `<screens>` of its own.**
  An unsaved, edited setup carries real geometry and must win over a stale
  preset name still sitting in the attribute.
- `presetFile` has no extension and no path; append `.xml` and try both
  preset folders.
- One hop only. A preset file carries `<screens>`, so it can never send you
  round again, and both parsers cap the depth anyway.
- **`ParseScreenSetupXml` reports the file the geometry actually came from**
  (`outGeometryPath`), and the plugins mtime-gate on **that** file as well as
  on `AdvancedOutput.xml`. Editing a setup in Arena rewrites the *preset* and
  leaves the pointer untouched, so watching only the pointer means the
  reload never fires.

`Bumper/` and `Random/` carry their own verbatim copies of
`ScreenSetupParser.{h,cpp}` and got the same fix plus the same
`lastGeometryPath`/`lastGeometryMTime` gating — all three were rebuilt
together. Any future fix here needs the same treatment.

### Slice sources

A project's `source` is either `""` (Resolume's live Advanced Output) or the
file name of a screen setup preset — the things Resolume writes when you use
the dropdown in the top left of the Advanced Output window. Pointing a
project at a saved preset is what removes the "load it in Arena first" step
entirely.

`screensetup_presets_dirs()` scans **both** `Presets/Advanced Output` (Arena
7, confirmed present on this machine) and `Presets/screensetup` (what
resolume.com's own docs still document, from Arena 5). Guessing one would
show an empty source list with nothing to explain it; scanning a folder that
doesn't exist costs nothing.

Naming a new project exactly like a saved setup binds it to that setup on
creation — the user asked for "da je isto poimenovan", and making the name
do the work beats another dialog.

`resolve_source()` takes only a `basename()` inside those folders, so a
crafted `source` can't walk out of them. The server only listens on
127.0.0.1, but the page is HTML served to a browser and the cost of getting
this right is one function call.

### Refresh

Pulls the live Advanced Output into the current project. The dot on the
button lights when `AdvancedOutput.xml`'s mtime is newer than the project's
capture — polled via `/api/ping`, which returns only that mtime and
deliberately parses nothing.

Refresh **never edits hidden lists**, even for slices that just disappeared: a
slice that comes back keeps its hidden state, and the plugins ignore names they
can't find. It does ask for confirmation when the incoming slice names have
*zero* overlap with the project's, because that almost always means Arena has a
different project loaded and refreshing would silently swap the layout out from
under the sequences.

Sequences it *does* offer to recalculate — see below.

### Position anchors: a sequence is a movement, not a list of names

A hand-built sequence is authored by clicking shapes on a picture of the wall.
What the user is drawing is a **movement across that wall**; the slice names
are an implementation detail they never think about. So every step stores an
`anchors` array alongside `steps`: for each clicked slice, where on the wall it
was at the moment it was clicked.

Anchors are **normalised to the wall's bounding box**, not raw composition
pixels. Consequences, both wanted:

- Moving or rescaling the whole wall as a unit changes nothing at all.
- Nudging *one* slice remaps only around that slice.

`captureAnchors( seq )` re-derives them, and is called after **every** mutation
of `seq.steps` (canvas click, Fill, Fill Ping-Pong, Clear, add/remove step) —
if any mutation site is ever added without it, that sequence silently stops
following the layout. `remapSequencesToLayout()` rewrites the steps from the
anchors via `resolveStepFromAnchors()`: closest anchor→slice pairs first, and
unique *within a step*, so a 3-slice step can never collapse into a 1-slice one.

Refresh runs `layoutPositionsMoved()` (>0.005 normalised, on slices present in
both layouts) and offers the remap; the `⟳` button in the Sequences sidebar
runs it on demand. A sequence with no `anchors` (authored before this existed)
keeps its steps and simply adopts the current layout, so it follows from then
on — its original positions are genuinely unrecoverable.

**The remap is often a legitimate no-op.** If slices only nudged and nobody
swapped places, every step resolves back to the same name it already had. That
is the correct answer, and it means "the plugin still looks wrong" after a
remap is *not* a sequence problem — go look at the geometry the plugin actually
loaded (`Chaser:   slice[i] ... quad(...)` in Resolume's log, one line per slice
on every reparse) and compare it against Arena.

### Generated patterns are not listed in the editor

`L-R, R-L, T-B, B-T, PINGPONG, ODD-EVEN, CENTER OUT, RND` are recomputed from
the visible slices on every save and written into `ChaserSequences.json`, but
never shown in the editor's list — the user's explicit instruction: "Te naj
bodo vedno narejeni [...] Prikazi tukaj samo tiste ki jih sam delam." They're
picked in Resolume's own Sequence dropdown, not here.

Two constraints fall out of that:

- **The generated block is written first and always has the same length**, so
  its indices never move. A Chaser instance pointing at `PINGPONG` keeps
  pointing at it however many sequences you add or delete.
- **RND is seeded from the slice names, not `Math.random()`.** It's
  regenerated on every save, so a real RNG would reshuffle it under your feet
  mid-show every time you touched anything. Same wall → same shuffle; it only
  changes when the slice set does.

`uniqueSequenceName()` also refuses the generated names, so Resolume's
dropdown can never show two entries with the same label.

## Two dropdowns: `Pattern` vs `Sequence`

The plugin panel splits the one flat sequence list in `ChaserSequences.json`
into two `FF_TYPE_OPTION` controls, on request ("Zelim lociti sekvence od
defolt ze vgrajenih sekvenc ... da je gumb kot scaling"):

- **`Pattern`** — the editor's generated patterns (L-R, PINGPONG, ODD-EVEN,
  …), with **`Off` always first**.
- **`Sequence`** — only the sequences the user authored; `(none)` when there
  are none.

`Pattern != Off` wins over `Sequence`. That is the *only* interaction between
them, deliberately: it keeps "why isn't the sequence I picked playing?"
answerable by looking at one control.

Details that matter:

- **The split is by the `generated` flag, never by name.** `SequenceFileParser`
  now parses it (`ParseBool`); renaming a pattern in the editor can't break
  the grouping. Both dropdowns are still populated at *runtime* from the
  file — a hard-coded pattern list in C++ would silently stop matching the
  day the editor's `PRESETS` change.
- `userSequenceIndices` / `patternSequenceIndices` map a dropdown position
  back to a slot in `cachedSequences`, so neither dropdown cares where its
  entries sit in the file.
- Both keep their selection pinned **by name** across a rebuild, the same as
  the single dropdown did.
- **Parameter indices shifted.** `Pattern` is index 1 (panel order *is*
  parameter order in FFGL, and it had to sit next to Scaling), so everything
  after it moved up one. A Chaser or Bumper saved in an older composition
  comes back with its values one slot out of place. Accepted deliberately;
  the alternative was appending `Pattern` after `Release`, which is not
  where it belongs.
- Applied to **Chaser and Bumper**. `Random` has no sequence concept — it
  only reads `hiddenSlices` — but its verbatim copy of
  `SequenceFileParser.{h,cpp}` was synced anyway to keep the three identical.

## Pixelmap mode (LED test cards + PNG export)

A second mode of the same window, reached with the `Sequences | Pixelmap`
switch: every slice is drawn as an LED test card (checkerboard, panel
coordinates, logo, metadata, deco) and exported as a PNG. Built to the Hybrid
Constructs "Creating Pixelmaps" description the user supplied.

**No FFGL code is involved and none should be.** A pixelmap is a picture made
in the browser and written to disk; `ChaserSequences.json` never sees it.
Settings live inside the project in `ChaserProjects.json`, which the plugins
don't read. `pluginPayload()` must stay untouched by this feature.

`server.py` needed nothing but two `STATIC_FILES` entries — `/api/asset` and
`/api/pixelmap`, and `outputVertices` / `screenWidth` / `compWidth` out of
`parse_screensetup()`, were all already there.

### Panel Size X/Y is pixels per panel, not a panel count

**The reference documentation is wrong here and its own screenshot proves
it.** The prose says *"Size X and Y are for the amount of LED panels in a row
and column"*, and that the physical size is the slice *"divided by the pixel
pitch"*. The numbers say the opposite, unambiguously:

- Size 200, pitch 5.00, slice 1008×1512 px
- shown physical size **5.0m × 7.6m** → `1008 × 5mm = 5040mm`, `1512 × 5mm =
  7560mm` ✓ (multiplied, not divided)
- shown grid 5 columns × 8 rows → `ceil(1008/200)`, `ceil(1512/200)` ✓

A panel *count* of 200 is also physically absurd. So Size X/Y is one panel in
pixels and physical size is `pixels × pitch`. Confirmed with the user before
building. Don't "fix" this back to the prose.

### `SLICE_DEFAULTS` is the user's own working setup, on purpose

The shipped defaults are not neutral house style — they are the settings the
user arrived at in his `HalaTivoli` project, folded in at his request so every
*other* project starts out the same. They came out of
`Preferences/ChaserProjects.json` → the project named by `activeProject`:

```
sizeX 200  sizeY 300      logo PixleMapLogo.png  logoSizePct 70
namePos Top Left          nameFontPct 5
powerPos/weightPos Don't Show
cross on  corners on      circle off  innerCircle off
```

Two consequences worth knowing:

- **`logo` is a filename, not blank.** `ChaserAssets/` is one folder shared by
  every project, so naming the file in `SLICE_DEFAULTS` is all it takes to make
  the same logo appear everywhere with nothing configured. A project overrides
  `logo` to use a different one, or sets it to `''` for none. A deleted file is
  safe: the load fails, `entry.failed` is set, nothing is drawn, and the export
  still completes because `awaitLogo()` resolves on `error` too.
- **Both circles ship off**, one turn after the inner circle was added. At a
  70% logo they run underneath it. They are not dead code — see the note below
  on why only one of the two can reveal a stretched output.

Because these defaults track a person rather than a principle, **`layout.js`
must not assert them**. It pins its own `BASELINE` into `pm.defaults` at the
top of each section and tests behaviour against that; §8 is the only section
that asserts what actually ships, and it exists so a later edit can't quietly
undo his setup.

### Logo and info font sizes are percentages of the slice's shorter side

`logoSizePct` 22, `nameFontPct` 2.2, `dataFontPct` 3.5 — all read as a percent
of `min(|ex|, |ey|)`, not as pixels.

Absolute pixels only look right at one slice size, and a real wall has none.
The reference card is a 1008×1512 slice where a 200 px logo and a 42 px name
read perfectly; the same numbers on the user's 426×347 slice made the logo
**58%** of the short side and stacked every label on top of it. That was the
reported bug, and no amount of tuning the numbers fixes it — a single number
cannot be right for two slice sizes at once.

The **shorter** side, not the area or the diagonal: it is what stops a long
thin slice (1655×168 is ordinary) from getting a logo taller than itself.

The keys were **renamed** rather than reinterpreted — `logoSize` →
`logoSizePct` and so on — because the unit changed. A stored `200` meant
200 px and would now mean 200% of the short side, i.e. a logo twice the
slice. `dropLegacySizes()` strips the old keys on load instead; the number in
them is a pixel count that no longer means anything.

Project-block font size stays absolute: it belongs to the whole map, so there
is no slice to be a percent of.

### Everything sharing an anchor stacks; nothing overlaps

The logo, the name and the data lines all default to `Center`. Drawn
independently they land exactly on top of each other, which is what a fresh
pixelmap looked like. `drawStack()` takes the items at one anchor, measures
them all, then lays them out as one column. `TopLeft` and `Resolution`
additionally **join into one line**
(`X 0,Y 0 // W 768 X H 1024`) when they share an anchor; move either to a
different position and they go back to being two labels. They no longer share
one by default — `topLeftPos` is `Top Left`, because it names the slice's
origin and printing it anywhere else makes you work out which corner it means.

### `Fit to Slice` is the default panel grid, and Size X/Y is a target

`panelMode` has two values. `Exact Pixels` is the original behaviour: Size X/Y
is a hard pixel size and the last row/column is whatever is left over.
`Fit to Slice` (default) treats Size X/Y as a *target*, takes the nearest whole
number of panels, and divides the slice by it, so every cell is identical and
none is clipped.

The user's real case: a 768×1024 slice at 200 px is 3.84 × 5.12 panels. Exact
draws 4 × 6 with a **24 px offcut** along the bottom — arithmetically honest
and useless as a test card, because the offcut reads as a mapping error at a
glance and its coordinate label claims an `F` row that isn't a row. Fit gives
4 × 5 cells of 192 × 204.8.

Rounding rather than flooring or ceiling: it stays closest to the size actually
asked for (5.12 → 5, 5.6 → 6).

**Anything sized off a cell must use the drawn cell**, `lenX * stepU`, not
`sizeX` — in Fit mode they differ. The coordinate font does; using `sizeX` gave
34 px where the cell wanted 32.64.

### At a middle anchor the logo owns the anchor, not the block

The logo is *not* just another item in the column. At a `... Center` anchor
`drawStack()` pins the **logo's own centre** to the anchor point and lets the
labels hang below it, instead of centring the whole column.

Centring the column looks equivalent and isn't. It puts the logo above the
slice's centre by half the height of everything under it — 65.6 px on a
639×516 slice at the defaults — and, worse, **moves the logo every time a
label is switched on or off**. Toggling Power alone shifted it 14 px; turning
all the labels off shifted it 65.6. So the logo drifts around while you
configure the card, which is exactly what "anchored" has to rule out. Pinned,
its position depends only on the anchor and its own size. `layout.js` §6 walks
every label combination and requires zero drift.

Only the middle row. `Top ...` and `Bottom ...` mean "pack against this edge",
where a block growing from the edge is right — and note `anchorUV()` insets
edge anchors by **2% of the slice** so labels don't touch the border, which is
easy to forget when writing an expected coordinate.

### Every label is prefixed, and the data lines are the dark ones

The wording is the reference card's, spelled out rather than terse:

| | |
|---|---|
| position | `X 0,Y 0` |
| resolution | `W 768 X H 1024` |
| physical size | `W 3.00(m) X H 4.00(m)` |
| power | `10.84A \| 230V \| 3 Phases` |
| weight | `Weight: 360.0kg` |

A card carries five numeric facts at once, so the prefix is what tells you
*which* one you're looking at from across a room — two unlabelled numbers
separated by a comma could be a position, a resolution or a size in metres.
Physical size is always metres to two decimals, never switching to mm below
1 m: a column whose unit changes with the slice can't be compared at a glance.

**Polarity:** data lines are dark badges with light text; the **name** is the
one that flips to a light badge, so it reads as the odd one in the column. This
is the way round the reference has it, and it is the right way round on a lit
wall — the data lines sit over a bright checkerboard, where a dark badge holds
up and a white one washes out. The name is also *smaller* than the data
(`nameFontPct` 2.2 vs `dataFontPct` 3.5), which looks backwards written down
but isn't: the name is one or two glyphs on an inverted badge and is already
the most findable thing on the slice, while the data is what somebody walks up
close to read.

Order within a shared anchor is logo, power, name, then the measurements. Power
sits *above* the name because that is the figure an electrician wants before
knowing or caring which slice this is.

### Power and weight are per square metre, and the reference card proves it

`powerPerSqm` 360 W/m², `weightPerSqm` 30 kg/m², `voltage` 230, `phases` 3 —
per m² of LED, the way panel datasheets and rental stock lists quote them, and
the only form that survives being applied to slices of different sizes.

These are not guesses. The reference card is 768×1024 px shown as 3.00 m ×
4.00 m, i.e. a 3.90625 mm pitch and exactly 12.00 m². At the numbers above:

```
weight  30 kg/m2 * 12.00            = 360.0 kg      -> "Weight: 360.0kg"
power   360 W/m2 * 12.00            = 4320 W
current 4320 / ( sqrt(3) * 230 )    = 10.844 A      -> "10.84A"
```

Both printed values fall out to the last digit, so the model is right rather
than merely close — including the three-phase divisor, which is the standard
`P / (√3 · V)` and not `P / (3 · V)`. Single phase is `P / V`.

`scratchpad/pmtest/refcard.js` re-derives every string on that card from the
real functions; it is the cheapest possible check that a change to the
formatting or the electrical maths still reproduces the thing it was copied
from.

### Two circles, and only one of them is a circle

`circle` is inscribed in the slice: built as a polygon in the slice's own unit
space, so on a non-square or rotated quad it comes out as the correctly fitted
ellipse. `innerCircle` (default on, `innerCirclePct` 80 = diameter as a percent
of the shorter side) is drawn with `arc()` straight in map space, so it stays
round at any slice aspect ratio and any rotation.

Having both is the point. The inscribed ellipse is stretched to the slice **by
construction**, so it looks correct no matter what the output does — it can
never reveal a stretch. A shape that is round in the pixelmap and arrives on
the wall as an oval says the output is being stretched, from across the room,
without measuring anything. That is what circles are on test cards for.

It works on a rotated slice because rotation preserves lengths and the
map→pixel transform is a uniform scale, so `min(|ex|, |ey|)` is the real
shorter side in pixels. Using the axis-aligned bounding box instead would
silently inflate the radius on every rotated slice; `scratchpad/pmtest/layout.js`
§5 pins that with a 31° slice.

**Trap when verifying it:** both SVG dumpers and `layout.js` originally threw
stroked arcs away (`arc() {}`, and a `stroke()` that only emitted M/L/Z), so a
check on the inner circle passed by drawing nothing at all. `layout.js` also
called `process.exit()` before the end of the file, so a section appended after
it never ran and still reported "all checks passed". Both were fixed; if a new
deco check looks suspiciously green, confirm the recorder actually records the
primitive and that the check runs before the exit.

### Auto Color gives every slice its own hue

`autoColor` (default on) spreads the hue of Color A evenly around the wheel in
slice order, descending, keeping Color A's and Color B's saturation and
lightness. So both colour controls stay live — they set the starting hue and
the two shades — instead of being dead while Auto Color is on. Slice 0 keeps
Color A exactly, so unticking the box is visibly a no-op for the first slice.

Hidden slices stay in the count: showing or hiding one must not recolour the
whole wall.

A wall of identically coloured test cards tells you nothing about *which* card
you're looking at from thirty metres up a truss. A hue does, without reading
anything.

Colours round-trip through 8-bit hex, so a hue read back out of one is
quantised by up to ~0.5°. Any test comparing hues needs a tolerance of about
1° — tighter than that measures the hex format, not the code.

### One renderer, two transforms

`drawPixelmap( ctx, tf, opts )` draws in **map space** — composition pixels
for the Input map, screen pixels for the Output map — and puts every point
through `tf`. The preview passes the fit-to-canvas transform; the export
passes identity onto an offscreen canvas the size of the composition (or the
screen). **The exported PNG is therefore the preview by construction.** Two
drawing routines would drift apart on the first fix; if a change ever needs
"just a small special case for export", it is the wrong change.

### The checkerboard is built in the slice's own unit space

`ex = v1-v0`, `ey = v3-v0`, `uv(u,v) = v0 + u*ex + v*ey`, `cellsU =
ceil(|ex|/sizeX)`. So a rotated slice gets a rotated grid, and the last cell
in each direction is clipped at `u/v = 1` rather than overflowing — which is
what keeps a test card off its neighbours.

**Deliberately no `ctx.transform()`**, even though it maps the unit square
onto the quad in one line: it would scale `gridWidth` out of its stated pixel
units and shear the coordinate text. Points are mapped by hand instead; there
are only tens of cells, so the cost is nil. Text is drawn upright at a mapped
anchor, and only `Info → Orientation: Rotated` turns it with the slice.

### Verified without a browser

The extension wasn't connected, so the renderer was checked the same way the
shaders are: `scratchpad/pmtest/harness.js` runs the **real** `pixelmap.js` in
a Node `vm` with a 2D context that records draw calls instead of painting,
against the **real** screen setups. It asserts cell counts equal
`ceil(w/200)*ceil(h/200)`, that no cell centre escapes its slice, that the
slice named `Slice` spans y 0..516 (no Y mirror), that the Output view really
draws `OutputRect` and not `InputRect`, and that on the rotated Odiseja wall
every cell edge is parallel to a slice edge (worst deviation: exactly 0°).
`svgdump.js` replays the same calls into an SVG so the result can be looked
at. Rebuild both rather than guessing if the pixelmap ever looks wrong.

**One false negative worth knowing:** Odiseja mixes rotated and axis-aligned
slices that overlap, so "collect the cells whose centre is inside the rotated
quad" also collects a neighbour's square cells and fails a correct renderer.
Render a one-slice fixture for that kind of check.

### Smaller decisions

- **Sparse overrides**, not a full settings copy per slice: `pixelmap.slices[
  name ]` holds only the keys that differ, over `pixelmap.defaults`, over
  `SLICE_DEFAULTS`. The reset arrow falls out of that for free — a row shows
  it exactly when the key is present.
- **Nothing selected = editing the defaults**, so "set the whole wall to
  128px panels" is deselect-and-type rather than select-all-and-type.
- **Overrides for slices that vanish are kept**, the same rule Refresh
  already follows for hidden names: a slice that comes back keeps its
  settings, and a stale entry is simply never looked up.
- **The Output view can be missing entirely.** Snapshots captured before the
  parser reported `outputVertices` have none, and the view says so instead of
  drawing an empty canvas. Real case: two of the user's three projects.
- **Logos wait before export, never before preview.** `awaitLogo` is awaited
  across every logo in use before the export canvas is drawn; the preview
  just redraws on `onload`. Without the await the PNG comes out logo-less
  whenever the image wasn't already cached — a bug that only shows on a fresh
  page load.
- **Set Folder is a `prompt()`**: WKWebView has no directory chooser, and
  `prompt` is already implemented in `ChaserEditorApp.m` (see the warning
  about the `WKUIDelegate` methods below — an unimplemented one makes a
  button like this silently do nothing).
- **Mode switching is one CSS class** (`body.pixelmap-mode`), not a DOM
  rebuild, so both modes keep their scroll positions and selections.

## Launching the editor (`chaser` command + the app)

`SequenceEditor/install.sh` installs two entry points:

- `chaser` — symlinked into the first writable directory on `PATH`
  (`/usr/local/bin` here). Opens the app; also `stop` / `restart` / `status`
  / `open` / `serve` / `autostart on|off`.
- `~/Applications/Chaser Sequence Editor.app` — double-click / Spotlight /
  Dock. Built from `ChaserEditorApp.m` by `install.sh` with `clang`.

Both point at the repo rather than copying it: editing `chaser-editor`,
`server.py` or anything in `static/` takes effect immediately (the app just
needs a reload, ⌘R). Only *moving the repo* requires re-running `install.sh`.

### The app owns the server's lifetime

Opening the app starts the server; quitting the app (⌘Q) stops it. Asked for
explicitly, and it also closes a bug that cost a full round of work.

`applicationDidFinishLaunching` used to **adopt** a server that was already
responding and leave it alone — "not ours to kill". The consequence was a
server that outlived every launch: one started on a Monday was still serving
on the Wednesday, from the source as it stood at Monday's import. When
`pixelmap.js` and `inspector.js` were added, that stale process 404'd both and
the page came up empty (see `saveState()` above for how that then ate the
user's projects). It now **stops whatever it finds and starts its own**, every
launch. Restarting a healthy server costs about a second and makes "the app is
running the current code" true by construction.

`chaser restart` had the mirror-image bug: it did `stop_server; open -a`, and
`open -a` on an already-running app merely activates it —
`applicationDidFinishLaunching` never fires again, so nothing started the
server back up. "Restart" reliably ended with **nothing running**. It now
`pkill`s the app first and waits for it to go, so the relaunch is a cold one.
(This is the same trap the testing notes below warn about; `restart` itself
walked straight into it.)

Autostart still works but is now near-pointless with the app installed, and
`chaser autostart on` says so: quitting the app stops the server regardless of
who started it.

### Why the app is a compiled Cocoa app and not a script or a browser window

It was both of those first. Two independent things forced it, in this order:

1. **TCC.** Both the editor and Resolume's preferences live under
   `~/Documents`, which is protected. When an `.app`'s `CFBundleExecutable`
   is a shell script, the process doing the access is `/bin/bash` — a system
   interpreter with no app identity — and TCC denies it with `Operation not
   permitted` and **no prompt the user could ever approve**. It fails only
   from Finder and works from the terminal (which already holds that
   permission), which reads exactly like "the app just doesn't do anything".
   A Mach-O executable inside the bundle carries the bundle's identity, and
   everything it spawns (bash → python3 → the server) inherits it.
2. **The Dock.** A Chrome `--app` window belongs to *Chrome*: no Dock icon
   of its own, no Cmd-Tab entry, and minimising it buries it under Chrome's
   icon. The user hit this immediately — "hočem minimizirati oz. poslati
   program v ozadje vendar ga potem zgubim ker se ne pojavi spodaj". Only a
   real app bundle with a real window gets its own Dock icon.

So: `WKWebView` on `http://localhost:8765`, own icon, own window, working
minimise / Cmd-Tab / ⌘Q. The page is byte-for-byte the one a browser gets.

Consequences worth knowing before touching `ChaserEditorApp.m`:

- **`NSAllowsLocalNetworking` in Info.plist is required.** App Transport
  Security blocks plain HTTP; without it the window comes up blank with no
  error anywhere.
- **The `WKUIDelegate` alert/confirm/prompt methods are required.**
  WKWebView silently swallows all three otherwise, and the editor uses them
  for every naming and deleting action — "+ New" would just appear dead.
  `prompt` must hand back `nil` on Cancel, not `""`: the JS treats a falsy
  answer as "backed out", and `""` would create a nameless sequence.
- **`runOpenPanelWithParameters` is required too — same trap, fourth
  method.** `<input type="file">` and `.click()` on it are *no-ops* in
  WKWebView until it exists: no picker, no error, no console message. The
  pixelmap's Logo `…` button shipped dead for exactly this reason. It must
  hand back `nil` on Cancel rather than `@[]` — an empty array reads as
  "chose nothing successfully" and leaves the input in a state where picking
  the same file again fires no `change` event. `WKOpenPanelParameters` does
  **not** expose the input's `accept`, so the png/jpg filter is hardcoded in
  the delegate and `uploadLogoFile()` re-checks the extension.
- **File drops are swallowed on `window`, not on the canvas.** A file dropped
  anywhere the page doesn't handle makes WKWebView *navigate to it* — the
  editor is replaced by the bare image with no way back but relaunching. So
  the handler catches every drop, including ones aimed at the sidebar or made
  in Sequences mode, and explains itself instead of eating them silently. It
  gates on `dataTransfer.types` containing `Files`, which is the only thing
  readable mid-drag, so ordinary in-page drags still work.

  **Debugging rule:** when something in this window does nothing at all —
  no error, no console output — suspect a missing `WKUIDelegate` method
  before suspecting the JS. Both known instances presented as "the button is
  dead". Check the server first: `POST /api/asset` and `GET /api/asset` can
  be exercised with `curl`/`urllib` in one pass, and an empty `ChaserAssets`
  folder proves the request never left the window.
- **The Reload menu item targets the app delegate explicitly.** Left to the
  responder chain it silently did nothing whenever the window wasn't key —
  AppKit disables a menu item no responder implements, so the click
  registers and nothing happens.
- **The app only stops the server it started itself.** One left running by
  `chaser serve` or the login agent is not the app's to kill just because a
  window closed.
- `~/Library/Application Support/ChaserSequenceEditor/app.log` records every
  launch and every launcher call. A GUI app that fails to start its server
  has no console to complain to, and "it opens an empty window" is not a
  diagnosable report.

### The launcher script

- **Autostart goes through the app bundle too**, not straight to python: the
  LaunchAgent runs `open -a "…/Chaser Sequence Editor.app" --args serve`,
  and the app's `main()` handles `serve` by starting the server and exiting
  before any window exists. A LaunchAgent running `python3 server.py`
  directly would hit the same TCC wall. Autostart is **opt-in** —
  `install.sh` never enables it.
- **`chaser-editor` finds python itself** rather than baking a path in at
  install time. LaunchServices hands the app a different environment than an
  interactive shell, and a hard-coded `/opt/homebrew/bin/python3` breaks the
  day Homebrew bumps a version.
- **"Is it running" is answered by querying the server**, never by trusting
  the pidfile — a stale pidfile after a crash or reboot would otherwise
  block startup forever. The pidfile only says *what to kill*.
- `cmd_stop` ends with an explicit `return 0`; without it a missing
  LaunchAgent plist made a successful stop report failure, which the app
  reads when shutting its own server down.

`AppIcon.icns` is committed. `make_icon.py` regenerates it (stdlib only, no
design tool in the loop) and only needs running if the icon should change.

### Two testing traps hit while building this

Both produced convincing false negatives; don't repeat them.

- `osascript … to quit` does **not** reliably kill this app. A stale
  instance survives, `open -a` then just activates it,
  `applicationDidFinishLaunching` never runs again, and the change under
  test looks broken. Use `pkill -f "Chaser Sequence Editor.app/Contents/MacOS"`.
- Sampling `lsof -iTCP:8765` in a loop **cannot** catch loopback HTTP — the
  connections are sub-millisecond. It missed a `curl` polling every 200 ms
  too. To prove the page actually loaded, check the mtime of
  `ChaserSequences.json`: the page calls `saveState()` on load, so a write
  at launch time is the proof.

## Build / install / test loop

Run from **inside this folder** (its own CMake project root):

```sh
cmake -S . -B build
cmake --build build --target Chaser
cmake --build build --target install_dev   # symlinks bundle into Extra Effects
```

**Shaders load from disk at `InitGL`** (`CHASER_SHADER_DIR`), same dev-loop
convention as SliceEdge: **every shader change requires remove/re-add of the
Chaser effect in Resolume** (or restart) — a rebuild alone isn't enough.

**Screensetup XML and Sequence File changes are different**: both are
re-read via an mtime check **once per `ProcessOpenGL` call**, so edits to
Advanced Output or to a sequence in the editor app show up live within
about a frame, with no remove/re-add needed — a real improvement over the
shader-reload limitation above, not subject to the same caveat.

I cannot drive the Resolume GUI or a browser myself. The user does all
in-app/in-browser testing (often with screenshots) and reports back — treat
their description of on-screen behavior as ground truth over my own
reasoning about the shader/parser.

## Excluded on purpose (don't re-propose)

- **No live Advanced Output Slice-geometry API** — still confirmed
  impossible; the fix was reading the saved XML file, not a new API.
- **No Blend Mode param** — rejected for SliceEdge for the same reason:
  the user uses Resolume's native per-layer Blend Mode.
- **No dedicated Strobe/Pulse mode** — `Sustain`/`Release` already give a
  hard on/off cut when set to extremes (e.g. `Sustain=1, Release=1`), same
  as SliceEdge's rejected-mode reasoning.
- **No internal clock / no cross-instance sync mechanism** — removed
  entirely in the v2→v3 rewrite (see "Architecture history" #3). `Step` is
  externally driven; with one Chaser instance per wall there's no
  cross-instance sync problem to begin with.
- **No Fill/Stretch scaling implementation yet** — the `Scaling` param
  (Mask/Fill/Stretch) exists for UI parity with the real product, but Fill/
  Stretch currently behave identically to Mask. Real Fill/Stretch needs a
  per-slice projective UV remap of the *entire* input texture into each
  (possibly rotated) InputRect quad — a materially separate rendering
  feature, deliberately deferred; ask before implementing, don't assume the
  scope.
- **Native macOS app (Swift/SwiftUI) for the sequence editor** — a local
  Python + HTML/Canvas web tool was chosen instead: no Xcode/Swift toolchain
  alongside the C++/CMake plugin, faster to iterate.
- **General-purpose vendored JSON library** (e.g. nlohmann/json) — the
  sequence file's shape is narrow and fixed, so `SequenceFileParser.cpp` is a
  small hand-rolled recursive-descent parser instead, keeping the same
  minimal-dependency philosophy as choosing tinyxml2 (2 files) over a
  heavier XML library for `ScreenSetupParser.cpp`.

## Key implementation details

- **The shader flips Y before the point-in-quad test.** OpenGL's `uv` has
  its origin at the **bottom** left; Resolume's Advanced Output XML measures
  `InputRect` from the **top** left of the composition. So `pixelPos` is
  `vec2( uv.x, 1.0 - uv.y ) * CanvasSizePx`, not `uv * CanvasSizePx`. Without
  the flip every slice is mirrored about the composition's horizontal centre
  line. This shipped broken for a long time because it is **invisible on a
  vertically symmetric test wall** — the mirrored slice lands exactly where
  another slice is, so the mask still lines up and only the *order* of the
  chase looks odd. It was finally caught from a screenshot of Resolume's
  output with slice outlines on: all four lit rectangles matched the four
  slices' `1080 - y` ranges to within a couple of pixels. The same line
  exists verbatim in `Bumper/shaders/bumper.frag` and
  `Random/shaders/random.frag` and was fixed in all three.
  Diagnostic trap this produced: "the plugin is playing the *old* slice
  positions" is what a Y mirror looks like from the user's chair, and it
  sent a whole round of work at the sequence data instead of the shader.
  When positions look wrong, compare the plugin's own per-slice log lines
  (`Chaser:   slice[i] ... quad(...)`, printed on every reparse) against
  Arena before touching sequences.
- **Slice data goes in a TEXTURE, never uniform arrays.** This was the
  single hardest bug in this plugin's history: `uniform vec2
  SliceVerts[1024]` + `uniform float SliceOpacity[256]` looked fine but the
  driver pads each default-block array element to a full `vec4`, giving
  5136 components against an Apple M3 Pro limit of **4096**. The program
  refused to link, `InitGL` returned `FF_FAIL`, and the SDK then silently
  deleted the instance — so the effect simply never rendered, with **no
  error anywhere in the Resolume log**. Slice geometry and opacity now
  travel in an `RGBA32F` texture (3 rows: v0/v1, v2/v3, opacity) read with
  `texelFetch`, which has no such limit. Don't reintroduce large uniform
  arrays.
- **Validate shader changes offline before shipping them.** A ~60-line
  host program creating a headless CGL 4.1 core context, compiling the real
  `.vert`/`.frag` from disk and printing `glGetProgramInfoLog` plus
  `GL_MAX_FRAGMENT_UNIFORM_COMPONENTS` is what finally produced the exact
  driver error above, after several blind round trips through the user.
  Rebuild that harness rather than guessing whenever a shader misbehaves.
- **A parameter setter must never return `FF_FAIL`.** The SDK's
  `instantiateGL` (`vendor/ffgl/source/lib/ffgl/FFGL.cpp:288-332`) pushes
  every parameter default into a fresh instance *before* calling `InitGL`
  and deletes the entire instance the moment any setter fails. An unknown
  index therefore has to be logged and ignored, never rejected.
- **`Echoes` HOLDS a hit visible for that many extra steps**, then plays
  the Sustain/Release fade over one final step — matching "each step will
  remain visible for 4 steps instead of 1, before it fades out". The first
  implementation instead stretched one envelope across a `(1+Echoes)`-step
  window, which merely made everything slower and dimmer; the user reported
  `Echoes = 1` as "like no echo at all". The look-back window is also
  capped at the sequence length so it can never wrap and re-match the same
  slice from the previous cycle.

- **Both files must load in the CONSTRUCTOR, not only in
  `ProcessOpenGL`.** This is the single most important thing in this file;
  it cost three rounds of "the plugin does nothing" before the Resolume log
  (`~/Library/Logs/Resolume Arena/Resolume Arena log.txt`, where every
  `FFGLLog::LogToHost` call lands — always check it first when diagnosing)
  proved it: sequences logged fine at construction while **no slice message
  ever appeared**, because `ReloadScreensetupIfChanged()` only ran inside
  `ProcessOpenGL`, and Resolume only calls that while the effect is
  actually rendering a frame. Until something rendered, the plugin knew
  about zero slices — and with zero slices the shader passes everything
  through, which reads exactly like "the effect is broken." Both reloads now
  run at the end of the constructor *and* at the top of `ProcessOpenGL`.
- **Neither reload may fail silently.** The `else if` that logs an
  unreadable file originally required `lastXmlReadable` to be true, so a
  file that was *never* readable logged nothing at all — a bad path looked
  identical to "loaded fine, just empty." Both reloads now also log on the
  first check (`!xmlCheckedOnce` / `!sequenceCheckedOnce`).
- **File reloads must run before `ProcessOpenGL`'s input-texture early
  return, AND the sequence file must also load in the constructor.** This
  cost two rounds of user-reported "Sequence just says (none)" before the
  real cause was found; keep both properties.
  1. *First (partial) cause:* `ReloadSequenceFileIfChanged()` was gated
     inside `if (sequenceSource == kSourceSequenceFile)`, so the dropdown
     never repopulated while Sequence Source sat on its Pattern default.
     Hoisted out — Sequence is always live, matching the real product.
  2. *Actual root cause:* every file reload sat **below**
     `if (pGL->numInputTextures < 1 ...) return FF_FAIL;`. A clip with no
     content produces no input texture, so `ProcessOpenGL` bailed at that
     line and neither the screensetup XML nor the sequence JSON was ever
     read — the plugin did nothing at all and the dropdown kept the
     constructor's "(none)" placeholder. Both reloads now run at the very
     top of `ProcessOpenGL`, before that check.
  3. *Also:* even with (2) fixed, the dropdown would only fill in once the
     layer rendered its first frame. `ReloadSequenceFileIfChanged()` is
     therefore also called at the **end of the constructor** (after
     `PT_SEQUENCE`'s `SetParamInfo`/`SetParamElements`, which it depends
     on), so the dropdown is correct the instant the effect is added.
  Verified independently that `SequenceFileParser` parses the real
  `ChaserSequences.json` correctly and that `SetParamElements` is a
  genuine runtime-updatable call (`FFGLPluginManager.cpp:414-432`, raises
  `FF_EVENT_FLAG_ELEMENTS`) — neither of those was ever the problem.
- All sequencer logic (current step, fade blend, pattern/sequence
  membership) runs **once per frame in C++** in `ProcessOpenGL`, iterating
  over the parsed+filtered+sorted slice list, producing one
  `SliceVerts[]`/`SliceOpacity[]` uniform array pair for the shader — no
  per-pixel sequencing logic, unlike SliceEdge's edge ray-marching.
  `chaser.frag` just finds which slice's quad (if any) contains the current
  pixel and multiplies by its precomputed opacity.
- **`InputRect` can be genuinely rotated** — confirmed on a real rig (a live
  Advanced Output setup with `orientation="-0.72..."` radians and 4
  non-axis-aligned vertices), not just a theoretical edge case. The
  originally-planned axis-aligned bounding-box simplification (mirroring
  SliceEdge's precedent for *rotated slice edges*) turned out to be wrong
  here: it made neighboring rotated slices' boxes visibly overlap. Fixed by
  keeping the real 4-vertex quad end to end — `ScreenSetupParser`/
  `server.py` store `x0..x3,y0..y3` in original order, `chaser.frag` and
  `SequenceEditor/static/app.js` both do a proper point-in-convex-quad test
  (cross-product sign check across all 4 edges, works for either winding
  order) instead of a bounding-box test. `minX/minY/maxX/maxY` is kept only
  as a convenience bounding box (canvas fit, composition-size sanity check,
  and the Sort Direction centroid math uses the true 4-vertex average, not
  the bbox center) — **never** for point-in-slice testing.
- **`ScreenSetupParser.cpp`** (tinyxml2, vendored at `Chaser/vendor/tinyxml2/`
  — Chaser-only dependency, not shared with SliceEdge, see `../CLAUDE.md`'s
  sharing rule) walks `ScreenSetup > screens > Screen > layers > Slice >
  InputRect > v`, extracting each slice's name and its real quad from
  `InputRect` specifically — **never `OutputRect`**, since the user's stage
  can have an advanced setup (stacked/rotated physical screens) where the
  output-side transform diverges wildly from the input; `InputRect` is
  "which part of my Resolume composition feeds this slice," the only thing
  Chaser needs.
- **`SequenceFileParser.cpp`** (hand-rolled recursive-descent JSON parser)
  reads `ChaserSequences.json` into `vector<ChaserSequence>`. Both parsers
  are exception-free by construction and degrade every malformed-input case
  to "return false / skip this element," never a crash.
- **mtime-gated reload**, checked once per `ProcessOpenGL` call for both the
  XML and (when `Sequence Source = Sequence File`) the JSON file — cheap
  `stat()`, only re-parses on an actual change.
- Integer params (`Steps`, `Width`, `Random Seed`, and the `Sort
  Direction`/`Sequence Source`/`Pattern` option indices) round with
  `static_cast<int>(value + 0.5f)` on `SetFloatParameter` — these feed real
  C++ array-index/modulo logic where float round-trip noise would be a bug.
- **Bounce clamps its window** to `[0, totalSlots - width]` instead of
  wrapping — a wide comet compresses against the wall on reflection rather
  than teleporting part of itself to the opposite side. Forward/Backward/
  Random windows wrap circularly (a true chase has no "walls").
- **Random is a pure hash of (step, seed)** — no shared mutable state, every
  instance computes the identical result independently.
- **Sequence dropdown is rebuilt by name, not index** — when the JSON
  sequence file changes, `UpdateSequenceDropdownIfChanged` diffs the new
  sequence-name list against the last one, and if different, calls
  `SetParamElements(..., raiseEvent=true)` and re-finds the previously
  selected name in the new list (falling back to index 0 if it's gone) —
  this is what makes "the visual output doesn't change abruptly" when you
  rename/reorder/add sequences in the editor app while Chaser is running.
- Plugin unique ID (`"CHSR"`) stayed the same across every param-layout
  rewrite (v1→v2→v3) even though old saved values don't map sensibly onto
  new param meanings — any composition with an older Chaser instance needs
  it removed and re-added after rebuilding, same as a shader-reload caveat.

## Communication norms for this project

- The user writes in Slovenian; respond in whatever language they use.
- The user does the actual in-Resolume/in-browser testing and reports back
  with screenshots — after any shader/param change, tell them what still
  needs a remove/re-add vs. what now live-reloads (see above), and ask them
  to test and report back. Don't claim a fix works until they confirm.
- Prefer researching Resolume/FFGL-specific behavior (WebSearch/WebFetch:
  Resolume forums, resolume.com/support docs, and — as happened here —
  the actual competing product's own support docs when reimplementing its
  workflow) over guessing when the question is host-specific.
- Commit with detailed messages explaining the *why* behind shader/behavior
  changes, matching the style already established in `../SliceEdge`'s git
  history.

## Hidden slices (the editor's slice list)

The Sequence Editor's sidebar lists every slice with a visibility toggle.
Hiding a slice writes its name into a top-level `"hiddenSlices"` array in
the same `ChaserSequences.json` the plugins already watch, so no new file
or reload mechanism was needed.

All three plugins (Chaser, Bumper, Random) drop hidden slices from their
slice list **entirely** before anything else happens. That matters for more
than just "don't light it": the shader's point-in-quad test is
first-match-wins, so with overlapping slices the topmost one always won and
the one underneath was unreachable. Removing a hidden slice from the list
takes it out of the hit test too, which is exactly why this feature was
asked for.

- `Random` has no sequences of its own but still parses this file (via its
  own copy of `SequenceFileParser`) purely for the hidden list -- a slice
  hidden in the editor must be hidden for every plugin, not only the
  sequence-driven ones.
- Hiding is **purely a visibility flag and must never edit the sequences.**
  The first version also stripped the hidden name out of every step, which
  meant "Hide all" silently wiped every sequence the user had built and
  unhiding could not bring them back -- it destroyed real work before it
  was caught. It was never needed either: the plugins filter hidden slices
  out of their slice list, so a hidden name sitting in a step is simply
  never looked up. Hiding has to be fully reversible.
- Hidden slices are drawn in the editor as a dashed **outline with no
  fill**, in a first pass underneath the visible ones. Both details matter:
  a hidden slice is typically a large one covering the whole stage (that is
  usually *why* it is being hidden), so filling it -- or drawing it after
  the visible slices -- paints straight over everything underneath and
  hiding it appears to do nothing.

## Pattern generators in the editor (PINGPONG / ODD-EVEN / CENTER OUT / RND)

The reference product's `BlinkyBlink | RND | PINGPONG | ODD/EVEN | CENTER
OUT` row is **not a set of plugin features** — those are just *sequence
names* the user generated in its companion app, and the plugin only plays
whichever one is selected. That is why none of this touches the plugins:
they stay dumb players, and the generators live entirely in
`SequenceEditor/static/app.js`, writing ordinary steps into ordinary
sequences.

The original builds them with a **Factory** (auto-clusters slices into a
grid from their centre points, then applies Direction / Block / Modulo /
Flip / Mirror / Shuffle) and with **Fill / Fill Ping-Pong / Clear** buttons
in the step bar.

What's implemented here, and why it's shaped this way:

- **Ordering-based, never grid-based.** Sorting the visible slices by centre
  X, centre Y, distance-from-wall-centre, or at random covers every pattern
  offered (`buildSteps`). Only whole-row / whole-column sweeps would need a
  real grid, and auto-clustering an irregular wall of differently sized
  panels into rows and columns is the one part that would be fragile here --
  so it is deliberately out of scope. Confirmed with the user before
  building. If it's ever wanted, add it to `buildSteps` rather than
  reintroducing patterns into the plugin.
- `modulo: N` puts the slice at ordered index `i` into step `i % N`, which
  is exactly what makes ODD/EVEN (`modulo: 2`) — same trick the original
  documents for its Modulo control.
- Ping-Pong uses a period of `2N-2`, so the there-and-back cycle has no
  duplicated step at the seam and loops cleanly. `N <= 1` falls back to a
  plain repeat to avoid dividing by zero.
- Generators read **visible slices only** — a hidden slice must never end up
  in a generated sequence, which is the whole point of hiding.
- Wall centre is the **mean of slice centres**, not the bounding-box middle,
  so one far-flung slice can't drag the perceived middle away from where the
  mass of the panels is.
- `Clear` is the only deliberately destructive control in the step bar and
  asks for confirmation first — after "Hide all" once silently destroyed the
  user's hand-built sequences, destructive-by-default is not acceptable here.

**These started as buttons that created a sequence per click; they are now
automatic and invisible in the editor.** See "Generated patterns are not
listed in the editor" above for the current arrangement and the two
constraints it imposes (stable leading block, seeded RND). The `buildSteps` /
`repeatSteps` engine described here is unchanged — only who calls it, and
when, changed.
