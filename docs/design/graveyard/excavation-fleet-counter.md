# The unit's excavator list, and its wear

**Lived:** `src/Unit/unit.h:109-116, 206` and `src/Unit/unit.cpp` (at `19d3f31`):
the `Unit::Excavator` struct (`id`, `gridPos`, `method`, `depth`, `rate`, `wear`)
and `std::vector<Excavator> excavators`. It was seeded with one scoop at 526,
grown to 2 / 4 / 8 machines by two copies of the same spawn block in
`UpgradeModuleTier` (1084) and `DebugUpgradeModuleTier` (1258), worn by the clock
in `Update` (158), by `EMERGENCY_HARVEST` in `ProcessExtraction`, and by each
dig's `wearDelta`. The count of machines with `wear < 1` was the dig's machine
count (1581) and the excavation module's energy draw (1391).
**Removed:** the commit carrying this record: *Balance the dig rate*
**Replaced by:** `EXC_MACHINE_COUNT_PER_TIER` read through
`ExcavationSystem::MachineCount()`, and wear as **time in the shop**:
`DigEngine::Availability`, with `EXC_WEAR_PER_PACE_S` and `EXC_SERVICE_SECONDS`
in `excavation_constants.h`

## What it was

The unit's own record of its fleet: a list of excavators, one entry per
machine, each with a method name, a rate in kg/hr and a wear from 0 to 1. A
machine at wear 1 stopped counting, and the dig ran with however many were
left, but never fewer than one.

## Why it went

**Nothing ever repaired it.** Wear only went up. A tier upgrade re-fitted the
machines' method and rate, but left their wear alone. Three charges stacked:

- the clock, in `Update`, whether the machine was digging or not
- the work, in `ProcessExtraction`. A comment there said wear "now follows the
  work done rather than the clock", but the clock charge was never taken out
- each machine was charged the whole fleet's `wearDelta`, which was already
  multiplied by the machine count

Eight bucket wheels flat out were all spent in under three game days. Four
augers on a tier-2 pit lasted twelve. After that the unit dug at one machine's
rate for good. The console showed the same rate it would for a whole fleet:
its `wear` field was never fed. Measured through the real unit
(`colony_pit_timing trace 2`), the tier-2 rate fell from 280 t a day to 70 on
day 13 and never came back.

It also counted machines twice. `EXC_MACHINE_COUNT_PER_TIER` already held the
same 1 / 2 / 4 / 8 on the excavation system, and rebuild-plan Phase 5 had
scheduled the list to die in its favour.

## What survived

- **The fleet sizes**, 1 / 2 / 4 / 8 by tier, now read from
  `EXC_MACHINE_COUNT_PER_TIER` only.
- **Wear as the cost of a fast machine.** The machine table's Wear stat is
  now *time in the shop*. A machine wears at its table rate times its pace for
  every second of work, and when it is worn through it is serviced for three
  game days. Its availability is `1 / (1 + wear rate x service time)`. The
  bucket wheel flat out spends 14% of the day in the shop, the auger 2.5%. This
  is a share of the time, not a state, so it never leaves a dead fleet.
- **`EMERGENCY_HARVEST`'s wear cost.** It is now extra wear per second
  (`EMERGENCY_HARVEST_WEAR_PER_SEC`), so the directive's +50% nets out at about
  +15-20%.

## What would bring it back

Machines the player owns one by one: built, damaged, repaired or replaced, each
with its own history. The design calls for exactly that when MACHINERY and
spare parts exist (excavation-design.md §4; the open question "machine wear
feeding a spare-parts economy needs the Manufacturing unit"). Bring it back
with a repair path in the same change, and show each machine's state in the
console. A wear counter with neither is this bug again.
