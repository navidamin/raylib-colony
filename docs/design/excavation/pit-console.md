# The Pit in the Block — the excavation console as built

**Status: BUILT** — direction A of the three on the "Excavation directions"
design canvas (A · Pit in the block, B · Shaft and levels, C · Fleet on the
map). The player picked A. This records what was built, the rules it runs on,
and what was decided while building it.

## The loop

1. **Tap the cap** for the pit's first corner. The footprint follows the
   pointer, in whole lattice spots.
2. **Tap again** for the opposite corner.
3. **Pull down** for the floor, and tap. Each bench is one depth layer
   (0–12, 12–34, 34–68, 68–120 m) and steps in one spot per side.
4. **Read the plan.** The column's PLAN tab and the ORE IN THE PLAN plate show:
   - the rock to move, split into ore and waste, and the strip ratio
   - ore and grade bench by bench
   - **how the ore is known**: measured / indicated / inferred, on the
     knowledge map's own key

   When 30% or more of the ore is only inferred, the plate says
   "— a bet" in amber.
5. **START CUT.** The machine takes the pit out bench by bench, top down, in
   rows. The bench tag on the ruler reads how far the bench is cut and how
   many days the pit has left at the current rate.
6. PAUSE / RESUME, or STOP (what was dug stays dug). A finished pit stays cut
   into the block, and the next one can't overlap it.

A right-click (or the console's cancel) steps back one stage of the drawing.

## Rules

| Rule | Where | Why |
|---|---|---|
| A bench is a depth layer, inset one spot per side per bench | `PitPlan::Bench` | A pit wall can't stand vertical. One spot per side is the coarsest step the lattice allows |
| Deepest pit = min(4, (min(w,h)+1)/2) benches, and the tier's limit | `PitPlan::MaxBenchesFor`, `ExcavationSystem::MaxBenches` | The insets must leave a floor. The pull says WIDEN TO GO DEEPER or THIS TIER'S DEEPEST when it hits either |
| **Ore is the richer half of its layer**: estimated grade ≥ the midpoint of the layer's 5th and 95th percentiles; a layer with less than 15% spread is uniform and all ore | `PitLayerGrades`, `EXC_PIT_ORE_SPLIT` | A cutoff at 1.15 × the median was tried first. H2 at cell (5,5) covers 70% of the lattice at a flat 0.51, so the median *was* the cluster and nothing was ore: "all waste". Percentiles find the cluster wherever it sits. Dump with `colony_inspect X Y 3 pit` |
| The plan reads the **estimate**, never the truth; dug faces show the truth | `SummarisePit`, `ExcConsoleOre` | The plan is the bet, and the walls are what the bet found |
| Knowledge class per spot comes from the survey console's knowledge model, at the bench's mid-depth | `ExcavationSystem::Summarise` | The two consoles must agree about what is known |
| A plan is refused if a cut is running, it's too small for its depth, deeper than the tier, outside reach, or over a pit already dug | `CheckPlan` | Said in orange on PLAN while drawing, and in the log. A footprint that can't be taken is refused **at its second corner**, which stays live; it used to be refused only after a floor had been pulled for it |
| While a pit is planned, cut or paused, **the automation keeps its hands off**: spot, depth, pace and target stay the player's. AUTO still picks the machine, per bench | `ExcavationSystem::Dig`, `AdvanceCut` | The target flipping to "whatever this spot is mostly made of" mid-cut changed what the plan meant |
| A chosen machine that can't reach a bench pauses the cut and says why. AUTO swaps to one that can | `AdvanceCut` | The player's pick is the player's call |
| **Between pits**, the automation level decides: MANUAL waits for a pit; BASIC/TRAINED/EXPERT dig where they judge best, at their output cost | `ExcavationSystem::Dig` | MANUAL used to dig whatever spot was last clicked. The console has no spot picker, so that spot was invisible. BASIC stays the default, so an unopened unit still works |
| Between pits the automation sets the pace, and PACE says SET BY BASIC (or TRAINED, EXPERT) and takes no touch. **A machine picked in the bay stays picked**: the automation works the ground with it, at its own share of that machine's ceiling | `SyncToGround`, `XcPaceHeldBy` | The automation used to set the machine every tick, so a pick lit for one frame and the card named another machine. A pace dial that snapped back read as broken |
| ORE MEANS — the target — is the player's once picked | `ExcavationSystem::ChooseTarget` | Locked while a cut runs. The plan was read against it |
| **Until it is picked, a pit being drawn is read for the ore it holds most of** ("richest here"), and taking the plan takes that ore | `ExcRichestTarget`, `ApplyExcavationActions` | The unpicked target follows the automation's spot. A first pit read for it came out "0 t Fe" on ground rich in carbon |
| The plan's figures are re-read at once when ORE MEANS changes, and twice a second otherwise | `ExcRefreshSummary` | They were cached by footprint alone, so a chip tap renamed the old figures, and a survey or the automation's digging never reached them |

## The view

- **The block is the survey console's block**: same ground, cap, fog and
  frame. The excavation console tilts it more steeply (0.62 rad against the
  survey's 0.42), because at 0.42 a bench's near wall hid the floor below it
  and a three-bench pit read as one slot. It is still fixed but for yaw.
  See `../graphics/dark-plating.md` §10d.
- The column is **DIG | PLAN**:
  - DIG: the status row, the machine card, PACE and POWER CAP, OUT / GRADE /
    WASTE / DILUTION, and BETWEEN PITS.
  - PLAN: the plan, how the ore is known, the bench table, and ORE MEANS.
  - The tab follows the phase on a phase *change* only, as the survey
    console's does.
- The dock holds the machines, the locked bays and AUTO.

## Code

| File | What |
|---|---|
| `src/Excavation/pit_plan.{h,cpp}` | `PitPlan` (geometry, bench order), `PitLayerGrades`, `PitOreStrength`, `SummarisePit` |
| `src/Excavation/excavation_system.{h,cpp}` | `CutState`, `SetPlan` / `StartCut` / `PauseCut` / `ClearPlan`, `AdvanceCut`, `Summarise`, `ChooseTarget`, the console state `Dash()` |
| `src/ui/exc_dash.{h,c}`, `exc_dash_internal.h` | the console: state, phases, gestures, the pit drawing, dock, plate, pill, tags, cursor |
| `src/ui/exc_column.c` | DIG and PLAN |
| `src/ui/holo3d.c` | `Holo3D_DrawPit` — benches cut into the block, ore on the dug faces |
| `src/Engine/rendermanager.cpp` | `FeedExcavationConsole`, `ApplyExcavationActions`, the branch in `DrawModularUnitView` |
| `tests/test_pit_plan.cpp`, `tests/test_dig_rate.cpp` | geometry, row order, the summary, refusals, the cut, the cutoff, MANUAL waiting |

The panel this replaced is in
[`../graveyard/excavation-shaft-panel.md`](../graveyard/excavation-shaft-panel.md).

## Instruments

- `tools/preview/preview.sh --module excavation --tier 3 --holes 4` plus:
  - `--pit x0,y0,x1,y1,benches` with `--cut planned|cutting|paused|done` and
    `--dig-days N` stage a pit
  - `--gesture span|depth` shows a pit half drawn
  - `--col dig|plan` holds the column tab
  - `--ai 0..3` sets BETWEEN PITS
  - `--yaw R` turns the block
- `colony_inspect X Y 3 pit` dumps every resource's per-layer percentiles,
  cutoff and ore share.
- `colony_pit_timing` times a typical pit at each tier through a real unit's
  `Update()`. It prints every factor on the dig rate and their product, what
  each machine moves, and five days between pits at 60 fps with the frame
  cost. `trace TIER [DAYS]` logs a pit day by day; `between TIER [DAYS]` runs
  the automation alone.
- `colony_sim` checks the design's claims across five kinds of player. Its
  HANDS-ON player digs through pits.
- `/extraction/` (the extraction sandbox) reaches the console. Its controls
  are under the SANDBOX chip in the header. `drive.py --bin colony_extraction`
  plays it with a real pointer.

## Balance

A pit's time is its ground over the dig rate, and the two were tuned apart. A
spot-layer was 1,000 t, set for "two to three game days at full pace" on the
old 8 x 8 lattice. The lattice is now 32 x 32, so the same ground holds sixteen
times the spots, and no unit reaches full pace. Measured through the real unit,
a 4 x 4 first pit took **598 game days**, over three hours at x1. Tiers 2 and 3
never finished at all, and one fault underneath made that worse.

What changed, in order of how much it cost:

| | Before | Now |
|---|---|---|
| **The fleet** | The unit kept its own excavator list. Its wear was charged three ways (clock, work, and every machine charged the whole fleet's work) and never repaired. A tier-3 fleet was down to one machine within days | `EXC_MACHINE_COUNT_PER_TIER` only. Wear is **time in the shop**: `DigEngine::Availability` = 1 / (1 + wear rate x 3 game days). The wheel flat out is in the shop 14% of the day, the auger 2.5% (graveyard: `excavation-fleet-counter.md`) |
| **The spot-layer** | 1,000 t | **25 t** (`EXC_DEPLETION_PER_MASS` 0.04), set from the pit |
| **Automation inside a pit** | Charged its 15% | Free. The console says the cost is "between pits" |
| **The end of a spot** | Tapered to a fifth of the rate over its last quarter (+40% per spot) | A bench is cut whole: no taper in a cut. Between pits the face still tapers |
| **The pace a pit starts at** | Whatever BASIC had left on the dial, 0.6 of the ceiling | Flat out (`DigEngine::FullPace()`) when a plan starts fresh. The dial is the player's from there |
| **A long tick** | Could empty a spot with time to spare and charge the rest to dead ground | The spare time carries on to the next spot (`EXC_MAX_SPOTS_PER_DIG`) |

A typical pit at each tier, cut by AUTO through the real unit on unsurveyed
ground (`colony_pit_timing`):

| Tier | Pit | Rock | Game days | At x1 |
|---|---|---|---|---|
| 0 | 4 x 4, 1 bench | 400 t | 10 | 3.3 min |
| 1 | 6 x 6, 2 benches | 1.3 kt | 8 | 2.7 min |
| 2 | 10 x 10, 3 benches | 5 kt | 12 | 4.0 min |
| 3 | 14 x 14, 4 benches | 12.6 kt | 8 | 2.7 min |

Surveyed ground digs up to three times faster (survey multiplier 0.35 to 1.0,
1.15 on a marked site). Between pits the automation moves about 40% of what a
pit does: its 15% cost, BASIC's cautious pace, and the slow scrape at the end of
each face. Planning a pit is the better way to dig, which is the point.

**The one knob** is `EXC_DEPLETION_PER_MASS`. It sets pit time and how long the
ground lasts together. At 25 t, tier 0's reach (8 x 8, one bench, 64
spot-layers) holds 1,600 t: about 37 game days of digging, 12 minutes at x1.
At tier 3, eight pits of the size above work out the whole block. Doubling the
spot-layer doubles both.

## Open

- **When the reachable ground runs out.** Pits of minutes make a block's life
  a few dozen pits. What a unit does when its block is worked out (move,
  re-site, deepen past bench 4) is not designed.
- **A pit cannot be deepened.** A plan may not overlap a pit already dug, so
  ground under a one-bench pit is lost to planning. Plan deep, or the console
  should allow a pit to be extended downward.
- **STOP keeps the whole footprint as dug.** A cut stopped at 15% records
  its full footprint at the benches it reached, drawn as a finished hole, and
  the 85% still in the ground can't be planned again. Same rule as the one
  above; the two want one answer.
- **Beneficiation, Operations and Directives** still draw the older unit
  chrome, which has no module tabs. The way back to a console is the module
  list on the left. The header changes under the player.
- AUTO's machine pick weighs precision by survey confidence at the spot. In a
  pit, where the ore is already decided, it may deserve a different rule.
- Parked by the player, not yet answered:
  - Should a hole's dig profile feed excavation?
  - Should core cards be comparable or sortable?
  - What should the surface sweep and the three empty tool bays do?
  - Should the cap be pale ice or lunar grey?
