# The unit window's bands around the console

**Lived:** `src/Engine/rendermanager.cpp`:
- `DrawSurveyModuleBar` (module tabs, ACTIVE pips, UPGRADE);
- the `DrawUnitTopBar` and `DrawUnitBottomBar` calls in the console branch of `DrawModularUnitView`.

**Removed:** A3 console layout, for the survey console only. Every other module still draws both bars.
**Replaced by:** `RenderManager::DrawSurveyHeader`, one 56 px bar

## What it was

The console window had four bands stacked around it:
- **The unit's top bar:** the unit chip, EXTRACTION UNIT, ONLINE, "Press S for Sect View", DAY N and the menu.
- **The module bar:** the five module tabs, the ACTIVE tier pips and UPGRADE.
- **The status strip:** four KPIs.
  - SWEEP: sweep confidence, MARKED SITE / UNMARKED.
  - CORES: sample confidence, CAL: n%.
  - SURVEY: survey progress, TIER n.
  - ENERGY: stored, kW draw.
- **The message bar:** the unit's latest message.

## Why it went

Together the bands took about 200 px of the 720 px window. The console was then letterboxed into what was left, at roughly 1024 x 512. Most of what they showed either repeated the console or was about the unit rather than the survey.

A3 merges the header and the module tabs into one bar and drops the strip and the message bar.

## What survived

- **Module tabs, tier pips and state, UPGRADE, the menu:** all in the merged header.
- **The unit chip:** now also the way back to the unit overview.
- **ONLINE and the day:** under the unit name.
- **ENERGY:** the header's energy chip, stored energy plus the module's draw in kW.
- **Unit messages:** they go into the console's own log (`SurveyDashFeed::unitMessage`) and appear on the ticker.
- **The number of cores:** the ticker's "N CORES".

## What was lost

The console no longer shows SWEEP, CORES with its calibration figure, or SURVEY.

SURVEY matters most: it is the figure the extraction pipeline multiplies by. All three are still on the status strip of every other module. That includes EXCAVATION, one tab away, which is where the multiplier is spent.

## What would bring it back

The survey total becoming something the player acts on from inside the console. For example, a target the survey has to reach before excavation may begin.

In that case it belongs on the stage, beside the delineation button, as the console's own figure. It does not justify bringing back a strip below the stage. The sweep figures belong with the SURFACE SWEEP tool, once that tool does something in the console.
