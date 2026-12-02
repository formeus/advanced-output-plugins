---
name: Chaser Sequence Editor
description: A sequence and pixelmap editor drawn in Resolume Arena's own interface language, so it sits beside Arena without a seam.
colors:
  mint: "#80ffd2"
  mint-2: "#a1fcd5"
  on-mint: "#1b1b1b"
  header: "#2a5345"
  tab-on: "#3a6b5a"
  header-hi: "#4d8c75"
  label: "#58a086"
  header-ink-2: "#c8d6d0"
  hold: "#ffbf3c"
  danger: "#ff5c6c"
  danger-solid: "#c42536"
  select: "#ffffff"
  ground: "#000000"
  panel: "#1a1a1a"
  row: "#1d1d1d"
  row-hover: "#242424"
  tab: "#2a2a2a"
  control: "#3a3a3a"
  control-hover: "#50504f"
  field: "#080808"
  field-border-focus: "#3a3a39"
  menu: "#0f0f0f"
  modal: "#202020"
  line-dash: "#666666"
  ink: "#f0f0f0"
  ink-2: "#b3b3b3"
  ink-3: "#939393"
  ink-off: "#5f5f5f"
typography:
  body:
    fontFamily: "Noto Sans, system-ui, -apple-system, sans-serif"
    fontSize: "13px"
    fontWeight: 400
    lineHeight: 1.35
  title:
    fontFamily: "Noto Sans, system-ui, -apple-system, sans-serif"
    fontSize: "12px"
    fontWeight: 600
    lineHeight: "24px"
  control:
    fontFamily: "Noto Sans, system-ui, -apple-system, sans-serif"
    fontSize: "12px"
    fontWeight: 400
    fontFeature: "tnum"
  label:
    fontFamily: "Noto Sans, system-ui, -apple-system, sans-serif"
    fontSize: "11px"
    fontWeight: 600
  group-label:
    fontFamily: "Noto Sans, system-ui, -apple-system, sans-serif"
    fontSize: "11px"
    fontWeight: 600
    letterSpacing: "0.04em"
  chip:
    fontFamily: "Noto Sans, system-ui, -apple-system, sans-serif"
    fontSize: "11px"
    fontWeight: 700
rounded:
  control: "2px"
  tab: "5px"
  modal: "12px"
spacing:
  seam: "2px"
  hairline: "1px"
  gap: "6px"
  pad: "8px"
  control-h: "24px"
  bar-h: "34px"
  rail-w: "64px"
  side-w: "264px"
components:
  button:
    backgroundColor: "{colors.control}"
    textColor: "{colors.ink}"
    typography: "{typography.control}"
    rounded: "{rounded.control}"
    height: "{spacing.control-h}"
    padding: "0 8px"
  button-hover:
    backgroundColor: "{colors.control-hover}"
  button-pressed:
    backgroundColor: "{colors.mint-2}"
    textColor: "{colors.on-mint}"
  button-disabled:
    backgroundColor: "{colors.tab}"
    textColor: "{colors.ink-off}"
  button-danger:
    textColor: "{colors.danger}"
    rounded: "{rounded.control}"
  button-danger-hover:
    backgroundColor: "{colors.danger-solid}"
    textColor: "{colors.ink}"
  button-publish-pending:
    backgroundColor: "{colors.mint}"
    textColor: "{colors.on-mint}"
  field:
    backgroundColor: "{colors.field}"
    textColor: "{colors.ink}"
    typography: "{typography.control}"
    rounded: "{rounded.control}"
    height: "{spacing.control-h}"
    padding: "0 6px"
  segment:
    backgroundColor: "{colors.row}"
    textColor: "{colors.ink}"
    height: "22px"
    padding: "0 6px"
  segment-current:
    backgroundColor: "{colors.mint}"
    textColor: "{colors.on-mint}"
  chip-hold:
    backgroundColor: "{colors.hold}"
    textColor: "{colors.on-mint}"
    typography: "{typography.chip}"
    rounded: "{rounded.control}"
    height: "20px"
    padding: "0 8px"
  chip-danger:
    backgroundColor: "{colors.danger-solid}"
    textColor: "{colors.ink}"
    rounded: "{rounded.control}"
    height: "20px"
    padding: "0 8px"
  header-bar:
    backgroundColor: "{colors.header}"
    textColor: "{colors.ink}"
    typography: "{typography.title}"
    height: "24px"
    padding: "0 3px 0 8px"
  panel-tab-current:
    backgroundColor: "{colors.tab-on}"
    textColor: "{colors.ink}"
    rounded: "{rounded.tab}"
    height: "26px"
  list-row:
    backgroundColor: "{colors.row}"
    textColor: "{colors.ink}"
    height: "26px"
  list-row-current:
    backgroundColor: "{colors.mint}"
    textColor: "{colors.on-mint}"
  rail-tab:
    backgroundColor: "{colors.panel}"
    textColor: "{colors.ink-2}"
    typography: "{typography.label}"
    width: "{spacing.rail-w}"
    height: "54px"
  rail-tab-current:
    backgroundColor: "{colors.mint}"
    textColor: "{colors.on-mint}"
  step-cell:
    backgroundColor: "{colors.tab}"
    textColor: "{colors.ink}"
    typography: "{typography.title}"
    rounded: "{rounded.tab}"
    width: "38px"
    height: "34px"
  step-cell-current:
    backgroundColor: "{colors.mint}"
    textColor: "{colors.on-mint}"
  menu:
    backgroundColor: "{colors.menu}"
    textColor: "{colors.ink}"
  menu-row:
    height: "28px"
    padding: "0 12px"
  dialog:
    backgroundColor: "{colors.modal}"
    textColor: "{colors.ink}"
    rounded: "{rounded.modal}"
    padding: "18px 18px 16px"
  status-line:
    backgroundColor: "{colors.ground}"
    textColor: "{colors.ink-2}"
    height: "22px"
    padding: "0 10px"
---

# Design System: Chaser Sequence Editor

## Overview

**Creative North Star: "One More Arena Panel"**

The editor is drawn the way Resolume Arena 7 draws itself, so an operator with Arena full-screen beside it reads both as one instrument. The evidence for every value is Arena's own web-remote stylesheet and Arena 7 screenshots; where this system departs from a literal Arena value it does so only for contrast, and says so.

It is dense, flat and black. Panels sit 2px apart on a black window, rows are separated by black rather than by drawn lines, type is small Noto Sans with no display size, and colour is almost absent. Colour is spent only on state: mint for what is on or current, amber for Hold and "not yet", red for failure and destruction. Teal is structure and never a state. Live is the quiet normal case: in Live the toolbar carries no state at all and the status line alone says what Resolume plays.

**Key Characteristics:**
- Black ground, #1a1a1a panels separated by 2px seams of black, no borders between rows.
- One bright colour, mint, meaning on / current; dark ink on it, always.
- Teal header bars as Arena draws an effect header; teal never signals state.
- Noto Sans 11/12/13px, weights 400/600/700, tabular numerals for every number.
- Flat everywhere except context menus (a hard 2px shadow) and the modal (a thick translucent edge).
- Small 2px corners on controls, 5px top corners on tabs and step cells, 12px only on the modal.

## Colors

A near-monochrome Arena grey ladder with one mint "on" signal and two warning hues that appear only when something needs the operator.

### Primary
- **Arena Mint** (mint): the only "on". A lit slice on the canvas, the current step, mode, segment and sequence row, a checked toggle, Play while playing, Publish while something is held, and the affirmative answer of a dialog (what Enter answers). Text on it is always On-Mint Ink.
- **Pressed Mint** (mint-2): hover on a mint surface, and the flash of any button while pressed.
- **On-Mint Ink** (on-mint): text, ticks and step-cell bars drawn on mint (and on amber).

### Secondary
- **Arena Header Teal** (header): group header bars in the side panel.
- **Selected Tab Teal** (tab-on): the selected panel tab, header-bar button hover, open collapsible groups, text selection. Deliberately darker than Arena's own #4d8c75 so 12px white text clears 4.5:1.
- **Share Teal** (header-hi): the thin bar in each step cell whose length is how much of the wall that step lights. A graphic, never a text ground.
- **Group Label Teal** (label): the small uppercase group labels inside menus and popovers.
- **Header Secondary Ink** (header-ink-2): the count beside a header-bar title.

### Tertiary
- **Hold Amber** (hold): Hold and "not yet / out of date" only. The Hold chip (filled, dark text), the Source changed and Monitor mismatch marks (amber outline and words).
- **Failure Red** (danger): red words and outline on destructive buttons and menu items at rest.
- **Failure Red Solid** (danger-solid): the fill of red chips (Not saved, Hold NOT working) and of a destructive control under the pointer, with light ink.
- **Canvas Selection White** (select): lasso, selection boxes, Directions and Factory selection on the canvas, plus a 10% white wash. Used on the canvas only, because mint there already means lit.

### Neutral
- **Ground** (ground): the window, the canvas backdrop, the seams between panels and rows, the status line.
- **Panel** (panel): toolbar, rail, side panel.
- **Row** (row) / **Row Hover** (row-hover): list rows and unselected segments; also an unlit slice on the canvas.
- **Tab** (tab): idle step cells, idle-disabled buttons, key caps.
- **Control** (control) / **Control Hover** (control-hover): every button and unchecked toggle.
- **Field** (field) with **Field Edge** (field-border-focus): sunk inputs and selects; the edge appears on hover and focus.
- **Menu** (menu) and **Modal** (modal): context menus and the dialog.
- **Dash Grey** (line-dash): dashed outline of empty step cells and the add-step button.
- **Ink ladder** (ink, ink-2, ink-3, ink-off): primary text; secondary text and labels; meta text, counts and placeholders (lifted from Arena's dimmer grey for contrast); disabled.

### Named Rules
**The One "On" Rule.** Mint means on or current and nothing else. If a mint thing is not the current, lit, checked, playing or pending-to-publish thing, it is wrong.

**The Structure Is Not State Rule.** Teal draws structure (headers, tabs, labels, share bars). Never use teal to say something is selected, active or wrong.

**The Live Is Quiet Rule.** In Live with every save landing, nothing in the chrome carries colour; state appears as a chip only for Hold (amber) or failure (red).

## Typography

**Body Font:** Noto Sans (with system-ui, -apple-system, sans-serif), one variable font inlined as data URIs, latin and latin-ext.

**Character:** Arena's own face at Arena's own sizes: small, dense, neutral. Hierarchy comes from weight and position, not size.

### Hierarchy
- **Body** (400, 13px, 1.35): the base size, dialog messages, the window default.
- **Title** (600, 12px, 24px line): header-bar names, step numbers, the selected wall name, Publish and the bar's one action.
- **Control** (400, 12px): buttons, fields, selects, menu rows, the status line; tabular numerals in fields.
- **Label** (600, 11px): rail tab words, header-bar buttons, key caps, counts and meta (counts at 400 in ink-3).
- **Group Label** (600, 11px, uppercase, 0.04em): menu and popover group labels in Group Label Teal.
- **Chip** (700, 11px): state chips; red chips run at 12px.

### Named Rules
**The No Display Type Rule.** Nothing is larger than 13px. A heading is a header bar, not a bigger font.

**The Tabular Numbers Rule.** Every number that changes (step numbers, counts, BPM, field values) uses tabular numerals so it does not shift.

## Layout

A fixed application frame on a black window, separated by 2px seams: a 34px toolbar strip at the top in groups divided by 2px black; a 64px mode rail of stacked tabs on the left; the wall canvas in the centre on black; a 264px side panel on the right of teal header bars over 26px rows divided by 1px black; the step bar (column-header step cells) and a 22px status line at the bottom. Controls are 24px tall (28px in dialogs and menus), spaced 6px inside a group with 8px group padding. Step cells are 38 by 34px, 3px apart, with an extra 6px before each downbeat (steps 1, 5, 9 ...) and a small tick above it. The toolbar gives way from the least-read item first (capture time, then the source select) so chips never lose their words.

## Elevation & Depth

Flat. Depth is tonal: ground black, panels and rows a step up, controls a step above that, fields sunk below the panel. Exactly two things leave the plane: context menus carry Arena's hard menu shadow, and the modal floats on a half-black scrim inside a 5px translucent grey edge.

### Shadow Vocabulary
- **Menu shadow** (`box-shadow: 2px 2px 2px #000000`): context menus and popovers only.

### Named Rules
**The Menus Only Rule.** No shadow anywhere except a menu. Panels, buttons, chips and the dialog are flat.

## Shapes

Nearly square. Controls, chips, fields, toggles and scrollbar thumbs use a 2px corner. Panel tabs and step cells round only their top corners at 5px, reading as column headers. The modal alone is 12px. Segments and list rows are square, packed edge to edge with 1px black between them. Icons are 14px stroked pictograms (1.75 stroke, round caps), 18px in the rail, 12px in header bars.

## Components

### Buttons
- **Shape:** 2px corner, 24px tall, 8px side padding.
- **Default:** Control grey with ink; Control Hover under the pointer; Pressed Mint with dark ink while held down; disabled drops to Tab with Ink Off.
- **The bar's one action (Export PNG):** a plain button with a bold word and a mint pictogram. Not a mint fill: beside segmented choices a mint button reads as one more selected option.
- **Publish:** plain and bold while nothing is held; mint with dark ink while edits are held back (Hold mode only).
- **Destructive:** transparent with red outline and words; solid red with light ink on hover.
- **Text and icon buttons:** transparent text button in ink-2 that brightens to ink; square 24px icon button.

### Chips
- **Hold:** amber fill, dark 11px bold word, 20px tall.
- **Failure:** solid red fill, light ink, short fixed words ("Not saved", "Hold NOT working"); the reason goes in the status line.
- **Not yet marks:** amber outline and amber words, no fill (Source changed, Monitor Check).

### Inputs / Fields
- **Style:** Field black, transparent 1px edge, 2px corner, 24px tall, tabular numerals.
- **Focus / Hover:** the edge turns Field Edge grey; no spinners on number fields.
- **Toggles:** Arena's 16px square: Control grey off, mint with a dark tick on, a light dash when mixed.

### Segmented choices (signature)
An option parameter as Arena draws one: equal-width 22px segments on Row, 1px black between, the chosen one mint with dark ink.

### Header bars and panel tabs
Header bars are teal, 24px, title on the left, 20px transparent buttons at the right end that hover to Selected Tab Teal. Panel tabs are 26px with 5px top corners; the selected one is Selected Tab Teal with bold ink.

### Lists
26px rows on Row with a 1px black bottom seam; hover lifts to Row Hover; the current row is a full mint fill with dark ink and a visible marker.

### Mode rail
A vertical strip of 54px tabs, 18px pictogram over an 11px word in ink-2; the current mode is a mint fill with dark bold word.

### Step cells (signature)
Arena's column headers: Tab grey, 5px top corners, bold tabular number over a 24 by 3px track holding a Share Teal bar sized to how much of the wall the step lights. Current is mint with dark number and dark bar, with a 5px mint notch pointing down from above. Empty steps are transparent with a dashed Dash Grey outline. The Monitor playhead is a 3px plain-ink bar under the cell: a position, not a state, so it carries no hue.

### Menus
Menu black, hard menu shadow, 28px rows with 12px padding, Control grey under the pointer, destructive items in red words that fill red on hover.

### Dialog
Modal grey, 5px translucent grey edge, 12px corners, half-black scrim, 120 to 160ms fade-and-rise. Buttons are 28px. The affirmative answer is mint; a destructive answer is the red outline instead, never mint. The focused button shows its ring even after a mouse click, because Enter answers it.

### Focus
One ring everywhere: 2px mint outline, 1px offset (2px in dialogs). On a mint surface the ring turns to ink. Fields focus by their edge with no offset.

### Canvas
Unlit slices are Row grey with a dark dot and grey edge; lit slices are mint with a lighter mint edge and dark labels; hidden slices dim to grey. Selection is white (dashed outline, 10% white wash). Envelope graphs use a mint wash under the curve. Pixelmap test cards are exported content and are not part of this system.

## Do's and Don'ts

### Do:
- **Do** keep mint for on and current only, with On-Mint Ink on every mint surface.
- **Do** mark the current row, mode, step and segment with a full mint fill.
- **Do** separate panels with 2px of black and rows with 1px of black instead of drawing lines.
- **Do** use Selected Tab Teal (tab-on) wherever text or an icon sits on teal and needs to be read.
- **Do** keep state chips to short fixed words and put the explanation in the status line.
- **Do** use white for selection on the canvas, never in the chrome.
- **Do** keep every motion under 300ms and honour reduced motion (all transitions off).

### Don't:
- **Don't** spend mint on a plain action: Export PNG and other bar actions stay grey with a mint pictogram.
- **Don't** put white or light text on Share Teal (header-hi); it is 3.46:1. Use it only as a graphic bar.
- **Don't** add shadows anywhere except menus.
- **Don't** mark the current row with a side stripe or left border; it is a full mint fill.
- **Don't** use amber for anything but Hold and "not yet", or red for anything but failure and destruction.
- **Don't** add a full-width state band; Live shows only the status line, Hold adds one chip and Publish.
- **Don't** introduce type above 13px or a second family.
- **Don't** use teal to show selection or state.
