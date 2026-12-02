---
version: 1
slug: "static-index-html"
primary_target: "static/index.html"
related_targets: ["static/style.css","static/app.js","static/inspector.js","static/fonts.css"]
---

# Surface: Sequence Editor (static/index.html, every mode)

Mode: **Operate**. One operator, two scenes: desk prep, and a dark venue at arm's length with
Resolume Arena full-screen beside the editor and the LED wall live. Task: author chase sequences
on a picture of the wall, preview them, set Factory grids, envelopes and per-slice directions,
watch what the plugins play, and design and export pixelmap test cards. Live / Hold is a setting
(Settings > Hold edits until Publish); Live, the default, shows nothing but the status line.
Must stay untouched: every JS-bound ID and behaviour, keyboard shortcuts, the save guard, the
exported PNG (drawPixelmap output), SLICE_DEFAULTS.

Decision taken without an interview (sub-agent run): the owner pinned the world in words, so no
roll and no decision page.

## Direction contract

THESIS: The editor is part of Resolume Arena: drawn in Arena's own language so it sits next to it
without a seam, with Live as the quiet normal case and only failures, Hold and "on" spending
colour. Refuses a branded companion app with its own signage, and refuses a full-width state band.

OWN-WORLD: Arena's palette and components, taken from its web remote's CSS and Arena 7
screenshots: black window, #1a1a1a panels 2 px apart, #1d1d1d rows on black separators, #2a5345
group header bars, #3a3a3a buttons (#50504f hover), #080808 fields, mint #80ffd2 for on / current
with #1b1b1b text, #0f0f0f context menus with a 2 px hard shadow, #202020 modal with a 5 px grey
edge. Noto Sans 11-13 px, no display type. Amber = Hold, red = failure, white = canvas selection.

STORY: Glance: the status line says Live and which wall Resolume plays; nothing else asks for
attention unless a chip appears (amber Hold, red Not saved / Hold is NOT working). Work: pick the
wall, click or paint slices into steps, play the preview, use Factory / Directions / Envelopes /
Pixelmap from the rail. Hold: turn it on in Settings, edit, Publish from the toolbar.

FIRST VIEWPORT: Top, one 34 px toolbar strip in black-separated groups: Wall + menu, Slices from +
Refresh (+ amber Source changed), state chips + Publish (Hold / failures only), Undo/Redo, Keys,
Monitor, Settings gear. Left, a 64 px mode rail of tabs (current mint). Centre, the wall on black
(lit slices mint). Right, a 264 px panel of teal header bars over black-separated rows. Bottom,
the step bar (column-header step cells, current mint with a notch) and a 22 px status line.

FORM: Resolume Arena 7's own interface language. seed: none (pinned) -- "restyle the whole editor
in Resolume Arena's own design language so it sits next to Arena as if it were part of it" (owner,
via SPEC.md). Signature move: step cells drawn as Arena's column headers (current mint + notch,
teal share-lit bar); second: option choices as Arena's segmented parameter rows.

FINISH: unreviewed and undocumented is unfinished; this build ends with the finish review, the verdict, DESIGN.md, and every shipping raster carrying its provenance
