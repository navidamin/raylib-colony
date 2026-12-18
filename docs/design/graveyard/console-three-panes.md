# The console's three panes

**Lived:** `src/ui/survey_dash_internal.h` (`LEFT_*`, `MID_*`, `RIGHT_*`,
`RACK_FIT_*`), `src/ui/dash_chrome.c` — `Dash_Panel` (1328 in the JS),
`Dash_Title`, `Dash_DrillBar` and its `DcGauge` pair, `Dash_Confidence`,
`Dash_DrillStats` — and the rack branch of `SurveyDash_Draw` / `_Press`
**Removed:** A3 console layout
**Replaced by:** the A3 layout — `src/ui/dash_stage.c` (dock, delineation
button, phase pill, ticker) and `src/ui/dash_column.c` (the DRILL | MAP column)

## What it was

The survey console as three bracketed panels side by side in a 1536 x 768
design space, letterboxed between the unit's top bars and its status strip:

- **left, SURVEY TOOLS** — the tool rack at full size, five bays on a spine,
  with a TOOL STATS panel under it
- **middle** — the block and its depth ruler, a DELINEATION bar under it
  (number, tier word, "isolate locks until MEASURED"), and the message log as
  a panel of its own
- **right, DRILL BAR** — SPINDLE and BIT TEMP gauges across the top, the drill
  well with its ruler, and a DRILL STATS panel of five segment bars

Every panel had the same bracketed frame and the same condensed title.

## Why it went

The block is where every decision is made: where to site, how deep, which
bed to isolate. It got about a third of the width, and less than half the
height once the bars above and below had taken theirs; on a 1280 x 720
window it drew at about 380 px. Three panels of equal weight read as a
dashboard of instruments to be watched, not a stage to act on. The log took
a whole panel to show one line most of the time, and the rack, the most
decorative thing on the screen, was the largest.

Three directions were mocked up. The player chose "block first" (A) and
asked for the knowledge map from the third one (C) to be one tap away. That
became A3.

## What survived

- **The rack's tools** are the dock's bays, with the same icons
  (`ToolRack_DrawIcon`) and the same data (`SurveyDashState::rack`). Unbuilt
  bays are dashed slots with a lock.
- **The drill well and its ruler** are `Dash_DrillWell`, on the column's DRILL
  tab. Their colours still come from the bed palette.
- **DRILL STATS** are TELEMETRY: the same five rows and the same
  green → red ramp, with "—" while nothing is running.
- **The DELINEATION bar** is the delineation button, top-left of the stage.
  It shows the same number and tier word and keeps the 95% gate as a tick.
  A tap on it opens the MAP tab.
- **The log** is the ticker, with one line, the core count and LOG · N. The
  ticker opens the full log over the stage.

The SPINDLE and BIT TEMP gauges did not survive. TELEMETRY's rotary speed
and temperature rows show the same two readings.

## What would bring it back

A screen much wider than it is tall, where the block can be large and the
instruments can still sit beside it. Or a phase of play where several
instruments have to be watched at once while the block is not what the
player is acting on. Neither exists today.
