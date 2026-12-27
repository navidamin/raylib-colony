# The excavation panel and its shaft dock

**Lived:** `src/Engine/rendermanager.cpp:7185-8434` (at `7cabc54`): `DrawExcavationPanel`,
the shaft dock (`ExcDrawShaftDock`, `ExcDrawShaft`, `ExcDockEven`), the diamond
rotary rig (`ExcRig`, `ExcVariant`, `EXC_VARIANTS`, `ExcDrawBit`, `ExcDrawStackSeg`,
`ExcDrawString`, `ExcDrawHead`, the tooth helpers), its heat field (`ExcHeatAt`)
and `ExcSlider`
**Removed:** the commit carrying this record — *Excavation console: a pit in the block (direction A)*
**Replaced by:** `src/ui/exc_dash.c` and `src/ui/exc_column.c`, fed by
`FeedExcavationConsole` in `rendermanager.cpp`, over `src/Excavation/pit_plan.cpp`

## What it was

The excavation module's centre panel, drawn in raylib directly inside the unit
view's centre region, between the old top bar, module selector and status strip.

- **Left:** the block model's plates, shaded by the estimated yield of the
  target. Clicking a plate picked the spot and the depth the unit dug, and
  excavation's own reach ring was drawn on it.
- **Middle:** the *shaft dock*, a strip with a square-shouldered, timbered shaft
  sunk to the selected depth. At its bottom was the concept sheet's diamond
  rotary rig: a motor box, an amber collar, a rod, and a cone of diamond-tipped
  cutters marching round. There were two variants, compact below T2 and heavy
  from T2 up.
- **Right:** the controls. TARGET chips, the PACE and POWER CAP sliders,
  AUTOMATION (MANUAL to EXPERT, with its output cost) and the MACHINE BAY with
  an AUTO chip, over a strip of readouts.

## Why it went

The player chose direction A, "pit in the block", from three directions on the
design canvas. In it the unit no longer digs a spot to a depth. The player
plans a **pit**: drag a footprint on the cap, pull down for the floor, read
the ore against the waste and how much of the ore is only inferred, then
START CUT. The machine takes the pit out bench by bench, top down. The panel
had no way to express a plan, a footprint, or a bench order.

The shaft went with the spot. A shaft is one face at one depth. A pit is a
volume with a floor per bench and walls that step in one spot per side.
Drawing the face of the one spot being worked would have shown the wrong
thing about where the work is.

Two more reasons:

- **The ground did not match.** The panel drew the block model in its own way.
  The new console is the survey console's own frame: the same block, the same
  regolith cap and the same knowledge fog, fed from the same `SurveyGround`.
  The two modules now cannot disagree about what is under the unit.
- **It was not c2d.** `CLAUDE.md` puts every console module through the c2d
  shim at 1536×1024 design space, using the whole window. This panel predated
  that rule.

**A behaviour went with it.** With automation at MANUAL, the old unit dug
whichever spot the player had last clicked, forever. The console has no spot
picker; the pit is how the player says what to dig. So MANUAL now means the
machine **waits** until there is a pit to cut (`ExcavationSystem::Dig`). The
default is still BASIC, so a unit nobody opens keeps working.

## What survived

Every control survived, moved:

| In the panel | In the console |
|---|---|
| TARGET chips | **ORE MEANS** on PLAN. The resources the ground holds anywhere in reach, locked while a cut runs. The pick now sticks: `ChooseTarget` stops the facade swapping it for "whatever this spot is mostly made of" |
| PACE, POWER CAP | the DIG tab's two sliders, unchanged in range |
| AUTOMATION | **BETWEEN PITS** on DIG. The same four levels and the same cost. They now drive the unit only while no pit is being cut |
| MACHINE BAY + AUTO chip | the dock on the left: the machines, two locked bays, and the AUTO bay |
| the reach ring | the dashed reach window on the cap |
| "the ground already worked out" | finished pits stay cut into the block |
| a depth this tier can't work, drawn but held back | the PLAN tab's refusals ("Deeper than this tier can dig") |

The rig art did not survive. The machine in a pit is now a small vehicle on
the bench floor (`ExcMarkMachine`), sized to be seen at the block's scale, not
up close.

## What would bring it back

**The rig**, if direction B ("Shaft and levels" on the same canvas) is ever
built. B is a shaft sunk to levels, with a cage and drifts, and the rotary rig
at the bottom of a shaft is that direction's natural machine. Its drawing code
is in git at `7cabc54` and needs no redesign, only a c2d port.

**The panel itself:** nothing. Picking a spot and a depth is now planning a
pit, and putting it back would mean two ways to say what to dig.
