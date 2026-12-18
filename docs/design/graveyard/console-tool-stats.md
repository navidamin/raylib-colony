# TOOL STATS — power, time and crew per survey tool

**Lived:** `src/ui/dash_chrome.c` — `Dash_ToolStats`; the `power`, `time` and
`crew` fields of `SurveyDashTool` and `SurveyDashState`; the `kStats` table in
`RenderManager::FeedSurveyConsole`
**Removed:** A3 console layout
**Replaced by:** Nothing

## What it was

The panel under the tool rack. It named the selected tool ("— DRILL (Point)")
and drew three rows of eight segments for its POWER, TIME and CREW.

## Why it went

The numbers were made up. Nothing in the game charges a survey tool power,
time or crew, so the feed filled the rows from a five-row table copied from
the reference mockup. `FeedSurveyConsole` said so in a comment: *the only
placeholder left on the console*. A panel that shows invented numbers next
to real ones teaches the player to distrust all of them.

The A3 layout has no slot for it. The dock is a column of bays, and it has
no room for a stats block.

## What survived

The question: should a survey tool have a cost profile the player compares
before picking it? It is parked with "what should SURFACE SWEEP and the three
empty bays do". The two have to be answered together, because a tool's cost
is part of what makes it worth picking.

## What would bring it back

Real costs. For example:
- energy drawn from the unit while the tool works;
- time from the tool's own rates, as `DrillSim` already has for the drill;
- crew taken from the sect.

Once those exist, show them on the dock: a long-press or a hover card on
the bay. The old panel position under the rack no longer exists.
