# The Graveyard — what was removed, and why

Code is cheap to delete and expensive to re-learn. When a part of this game is
retired, the **code goes** and the **reasoning stays** — here, one record per
part.

This directory is not an archive of source. Nothing here compiles, and nothing
here should be copied back. `git` already keeps the bytes; what git does not
keep is *why the thing was wrong*, and that is the only reason a future session
would otherwise resurrect it.

## The Rule

**Removing a part is a two-file change: the deletion, and its record here, in
the same commit.**

A record is owed by anything that was once reachable in the game, or that was
built deliberately and then abandoned. A typo fix, a rename, or dead code that
never worked owes nothing.

## What a record must answer

Five questions, in this order. If a record cannot answer the third and fourth,
the part is probably not ready to be removed yet.

| # | Question | Why it matters |
|---|----------|----------------|
| 1 | **What was it?** | Name, file, line range, and one sentence on what it did |
| 2 | **When did it die?** | The commit that removed it, so the bytes are findable |
| 3 | **Why did it go?** | The specific defect or the design that replaced it. "Unused" is only an answer if you also say what made it unused |
| 4 | **What survived?** | Which idea moved into the replacement, and where it lives now. Most retired parts are half-right |
| 5 | **What would bring it back?** | The condition under which resurrecting it would be correct — or `Nothing`, said plainly |

Write them as prose, not as a form. The failures are the value.

## The record template

```markdown
# <Part name>

**Lived:** `src/Path/file.cpp:120-180`
**Removed:** `<sha>` — <commit subject>
**Replaced by:** `src/Path/new_thing.cpp` (or `Nothing`)

## What it was
...

## Why it went
...

## What survived
...

## What would bring it back
...
```

## Index

Newest first. Empty until the first burial.

| Part | Removed in | Replaced by |
|------|-----------|-------------|
| [The unit's excavator list, and its wear](excavation-fleet-counter.md) — one entry per machine, worn three ways and never repaired, so a tier-3 fleet dug at one machine's rate within days | Balance the dig rate | `EXC_MACHINE_COUNT_PER_TIER` via `ExcavationSystem::MachineCount()`; wear as time in the shop (`DigEngine::Availability`) |
| [The excavation panel and its shaft dock](excavation-shaft-panel.md) — spot-and-depth plates, the timbered shaft, the diamond rotary rig, and MANUAL digging a clicked spot | Excavation console: a pit in the block | `exc_dash.c`, `exc_column.c` over `pit_plan.cpp` — plan a pit, cut it bench by bench |
| [The console's three panes](console-three-panes.md) — tool rack, block and drill bar side by side, bracketed, letterboxed | A3 console layout | the dock, the stage and the DRILL \| MAP column (`dash_stage.c`, `dash_column.c`) |
| [TOOL STATS](console-tool-stats.md) — power, time and crew per survey tool, from a placeholder table | A3 console layout | nothing — no tool has real costs yet |
| [The unit window's bands around the console](console-window-chrome.md) — top bar, module bar, status strip, message bar | A3 console layout | `DrawSurveyHeader`, one bar; unit messages into the console's log |
| [START DIGGING as a pointer tag](start-digging-pointer-tag.md) — an amber instruction that followed the pointer | A3 console layout | the pinned START DIGGING button and the hole tag |
| [Deepening a finished hole](deepen-finished-hole.md) — the drill bar's ruler re-planning a landed hole deeper | Console reset after a hole | `DashEndHole`: the bar goes back to dimmed and empty |
| [The console block's smooth blue cap](console-blue-cap.md) — a slope-shaded blue sheet with a grid, on a 16 x 13 grid over three tiny craters | Regolith cap | `h3d_paint_regolith_cap`, 32 x 32, eight craters and rolls |
| [The drill bar's earth tones](drill-bar-earth-tones.md) — the strata's own body, edge and grain colours in `DrillStratum` | One bed palette | `src/ui/bed_palette.h`, shared with the block |
| [The console block's zoom and tilt](console-block-zoom-and-tilt.md) — the wheel zoom and the 0.15–0.80 rad drag tilt | Yaw-only block | a fixed view that turns about its vertical axis |
| [The glass tint on unknown faces](fog-glass-tint.md) — a faint tint under the fog so the cut's planes read | Cut closes after a hole | the cut's own edges |
| [The section slice over the block](console-section-slice.md) — a flat panel through the site showing the beds | Cutaway | `Holo3D_DrawCutaway` |
| [The drill that was always turning](drill-always-turning.md) — idle creep from the first frame, and a drill bar that answered before a site | Start-digging | `DrillSim_Start` and the console's phases |
| [The depth hand-off to the ruler](console-depth-handoff.md) — the target flying to the drill bar with SELECT THE DEPTH | Stretch-to-depth | the stretched borehole on the block, `DashDrawBorehole` |
| [The C++ twin of the knowledge model](survey-knowledge-cpp-twin.md) — `survey_knowledge.{h,cpp}` and its six duplicated constants | Real-data integration, P3 and P5c | `src/ui/dash_knowledge.c`, called directly |
| [The four exploded plates](prospecting-exploded-plates.md) — prospecting's block model, and its two-click deviated aim | Survey console port, C1 | `src/Survey/survey_block.cpp` — one solid body, four beds |
| [The pre-manager Engine monolith](engine-monolith.md) — `Engine_copy.cpp`, never compiled | Excavation branch polish | the four `src/Engine/` managers |
| [`subcell_distribution_sim.py`](subcell-distribution-sim.md) — the Python model of the generator | Excavation rebuild phase 4 groundwork | `colony_measure_clusters`, measuring the real thing |
| [The flat excavation lattice](excavation-flat-lattice.md) — and its four cell helpers | Excavation rebuild phase 2 | the four-plate block model |
| [Excavator controls](excavator-controls.md) — `MoveExcavator`, `SetExcavatorDepth`, `SetExcavatorRate`, `GetExcavators` | Excavation rebuild phase 0 | `ExcavationSystem` public state |
| [Depth from the first excavator](extraction-depth-from-excavator.md) | Excavation rebuild phase 0 | `ExcavationSystem::selectedDepth` |
| [The flat per-cell fallback skim](extraction-fallback-skim.md) | Excavation rebuild phase 0 | nothing — `Dig` is unconditional |
| [`DescribeSelected`](describe-selected.md) | Excavation rebuild phase 0 | `EstimateSelected` |
| [`DEFAULT_WearAndTear`](wear-and-tear-parameter.md) | Excavation rebuild phase 0 | `DigResult::wearDelta`, `EXC_MACHINES[].wear` |

## Cross-references

| Where | What |
|-------|------|
| [`../excavation/README.md`](../excavation/README.md) | the module whose rebuild opened this directory |
| [`../../guides/feature-completeness.md`](../../guides/feature-completeness.md) | the six questions that decide whether a feature is reachable at all — a part that fails them is a graveyard candidate |
