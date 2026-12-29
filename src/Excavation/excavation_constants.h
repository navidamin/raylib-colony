#pragma once

#include "excavation_types.h"
#include "prospecting_constants.h"

// Excavation tier tables and tuning constants.
//
// Capability lives here as constant tables rather than branching logic, per
// docs/guides/module-architecture.md Part II §3. Engines answer capability
// questions (CanReach, CanWorkDepth); the UI asks rather than deciding.

// ---------------------------------------------------------------------------
// Reach
// ---------------------------------------------------------------------------
// Excavation reads the same fixed 8x8 lattice prospecting builds, and the same
// concentric-ring reach helpers -- but with the EXCAVATION module's tier, not
// prospecting's. That is deliberate and is where the gamble lives: when
// excavation reaches further than prospecting, the outer rings can be dug but
// not surveyed. See docs/design/excavation/excavation-design.md §2.
//
// The ring sizes themselves are prospecting's (PROSPECTING_REACH_PER_TIER),
// so the two modules stay on one lattice with one notion of distance.

// ---------------------------------------------------------------------------
// Confidence derivation
// ---------------------------------------------------------------------------
// Prospecting stores ONE confidence per sub-cell (SubCell::aggregateConfidence),
// not one per depth. Excavation needs per-depth confidence (design Rule 2), so
// it derives a per-depth view from what prospecting already exposes:
//
//   sweep evidence   -- aggregateConfidence, attenuated by depth, and only for
//                       layers the swept frequency band actually penetrated
//   sample evidence  -- mean element confidence of samples taken at that exact
//                       spot AND depth
//
// The two are combined as independent evidence: 1 - (1-a)(1-b).
//
// If prospecting ever stores confidence per depth directly, SiteView::
// GetConfidence is the single place to change.

// Aliases. The weights themselves live in prospecting_constants.h, because
// what a sweep and a sample tell you is a prospecting fact -- excavation is
// only a reader of it. Kept under the EXC_ names so existing call sites and
// tests are unchanged.
constexpr float EXC_SWEEP_CONFIDENCE_WEIGHT  = PROSPECT_SWEEP_CONFIDENCE_WEIGHT;
constexpr float EXC_SAMPLE_CONFIDENCE_WEIGHT = PROSPECT_SAMPLE_CONFIDENCE_WEIGHT;

// ---------------------------------------------------------------------------
// Estimates (the gamble)
// ---------------------------------------------------------------------------
// How wrong a completely unsurveyed reading can be, as a fraction of the true
// value. At confidence 0 a spot reads anywhere in truth x [0.4, 1.6]; at
// confidence 1 it reads exactly true. The bias within that band is a stable
// hash of the spot's coordinates, never a per-tick roll -- see
// EstimateEngine, Rule 1.
constexpr float EXC_MAX_ESTIMATE_SPREAD = 0.6f;

// The span a single spot can occupy relative to the cell average, matching the
// generator's SUBCELL_VARIATION clamp. An unsurveyed reading can say no more
// than "somewhere in here", which is exactly what makes surveying worth its
// cost -- see EstimateEngine::EstimateAt.
constexpr float EXC_SPOT_MIN_FACTOR = 0.3f;
constexpr float EXC_SPOT_MAX_FACTOR = 2.0f;

// Confidence at which the range is treated as closed and the spot reads as
// known. Slightly below 1.0 so a thoroughly surveyed spot does not sit at
// "almost certain" forever because of floating-point dust.
constexpr float EXC_CERTAIN_CONFIDENCE = 0.95f;

// ---------------------------------------------------------------------------
// Depth
// ---------------------------------------------------------------------------
// Deepest layer index each excavation tier can work. Machines narrow this
// further in Phase 3 -- this is the module-level ceiling.
constexpr int EXC_MAX_DEPTH_PER_TIER[] = { 1, 2, 3, 4 };

// ---------------------------------------------------------------------------
// The fleet
// ---------------------------------------------------------------------------
// How many machines the module runs at each tier. They all work the same spot;
// more machines means faster, same place. This is the only count -- the unit
// used to keep its own list of excavators, which wore out and was never
// repaired (graveyard: excavation-fleet-counter.md).
constexpr int EXC_MACHINE_COUNT_PER_TIER[] = { 1, 2, 4, 8 };

// ---------------------------------------------------------------------------
// The machine table
// ---------------------------------------------------------------------------
// Capability lives here rather than in branching logic. Every machine differs
// on every axis, so none is a strict upgrade on another.
//
// The pair that matters most is BUCKET_WHEEL and BUCKET_DRUM: both arrive at
// tier 1, and they are opposites. The wheel is fast, blunt and indiscriminate;
// the drum is slow, precise and choosy. Which one is right depends entirely on
// whether the ground was surveyed -- a precise machine collects the payoff of a
// survey, while a blunt one averages your chosen spot with its neighbours and
// throws that payoff away. On unsurveyed ground the wheel is genuinely the
// better tool, because covering ground beats aiming when you cannot aim.
//
// Science behind the stats is in docs/design/excavation/excavation-mechanics.md
// Part 1: counter-rotating drums cancel their own reaction force (precise, very
// low wear, moderate pace); bucket wheels trade force for volume; percussion
// buys depth in hard ground at a steep energy and wear price; augers are
// surgical but slow; pneumatic ignores hardness and eats consumables.
constexpr Machine EXC_MACHINES[] = {
//   id                      name              depth  prec  pace  power  wear  select  tier  tech
    { MachineId::SCOOP,        "Scoop",           1,  0.55f, 0.7f, 0.5f, 0.6f, 0.15f,  0, ""                   },
    { MachineId::BUCKET_WHEEL, "Bucket Wheel",    2,  0.45f, 1.8f, 1.0f, 1.5f, 0.10f,  1, "MechanizedDrilling" },
    { MachineId::BUCKET_DRUM,  "Bucket Drum",     2,  0.90f, 1.0f, 1.0f, 0.4f, 0.60f,  1, "MechanizedDrilling" },
    { MachineId::PERCUSSIVE,   "Hammer",          4,  0.70f, 1.2f, 1.8f, 2.0f, 0.40f,  2, "HeavyEquipment"     },
    { MachineId::AUGER,        "Auger",           3,  0.98f, 0.6f, 0.7f, 1.0f, 0.85f,  2, "HeavyEquipment"     },
    { MachineId::PNEUMATIC,    "Blower",          1,  0.88f, 1.0f, 1.6f, 0.3f, 0.70f,  3, "AutonomousFleet"    },
};

constexpr int EXC_MACHINE_TABLE_SIZE =
    static_cast<int>(sizeof(EXC_MACHINES) / sizeof(EXC_MACHINES[0]));

// ---------------------------------------------------------------------------
// Digging
// ---------------------------------------------------------------------------
// Mass moved per second by one machine at pace 1.0, before every other
// modifier: 240 t a game day. Nothing digs at that. What a tier-0 unit on
// unsurveyed ground actually moves is the product of everything stacked on it
// in ProcessExtraction and here -- module efficiency 0.75, survey 0.35, the
// scoop's pace ceiling 0.7, its time in the shop 0.975 -- about 43 t a day.
// colony_pit_timing prints that product, factor by factor, per tier.
constexpr float EXC_BASE_DIG_MASS = 12.0f;

// Fraction of a spot-layer removed per tonne taken: a spot-layer holds 25 t.
// Spot content varies by orders of magnitude between cells, so depletion is
// tracked as a fraction of that spot rather than an absolute.
//
// Set from the PIT, not from the face. A first pit is about 4 x 4 spots, one
// bench, at tier 0: at 43 t a day that is nine game days -- three minutes at
// x1 -- and half that once the ground is half surveyed. A tier-3 fleet moves
// some thirty times as much and is meant to cut a pit thirty times the size
// in about the same time, so every tier's pit lands in minutes, not hours.
//
// It was 0.001 (1,000 t a layer), tuned for "two to three game days at full
// pace" on the old 8 x 8 lattice. Two things broke that: the lattice went to
// 32 x 32, so the same ground holds sixteen times the spots, and full pace is
// a number no unit reaches. Measured through the real unit, a first pit took
// 598 game days -- over three hours at x1.
constexpr float EXC_DEPLETION_PER_MASS = 0.04f;

// Wear is time in the shop. A machine wears at its table rate times its pace,
// per second of work, and at 1.0 it is serviced for EXC_SERVICE_SECONDS before
// it digs again -- so its availability is 1 / (1 + wear rate x service time).
// The bucket wheel flat out is in the shop 14% of the day, the auger 2.5%.
//
// It replaces a per-machine wear counter that nothing ever repaired: a tier-3
// fleet of eight was down to the one machine the floor allowed within two game
// weeks, and the console never said so. See the graveyard's
// excavation-fleet-counter.md.
constexpr float EXC_WEAR_PER_PACE_S = 0.001f;
constexpr float EXC_SERVICE_SECONDS = 60.0f;   // three game days

// Most spots one dig call may move through when each empties with time to
// spare. Bounds the work in a stalled frame; at a frame's dt it is one.
constexpr int EXC_MAX_SPOTS_PER_DIG = 64;

// A nearly-empty spot yields less, but never nothing -- without this floor the
// taper is asymptotic and a spot never actually runs out.
constexpr float EXC_MIN_TAPER = 0.2f;

// How much of the surrounding waste a fully selective machine leaves in the
// ground. Never all of it -- some waste always comes along.
constexpr float EXC_MAX_WASTE_REJECTION = 0.8f;

// Pushing the pace costs selectivity: there is no time to be choosy. At full
// pace a machine loses this fraction of its selectivity.
constexpr float EXC_PACE_SELECTIVITY_PENALTY = 0.7f;

// Power drawn per unit of pace, on top of the machine's floor.
constexpr float EXC_POWER_PER_PACE = 1.2f;

// ---------------------------------------------------------------------------
// The reported rate
// ---------------------------------------------------------------------------
// The output rate is SMOOTHED before it is shown. The instantaneous figure is
// honest but unreadable: taper, depletion and the power cap all move it every
// tick, and a number that changes faster than it can be read carries no
// information. This is the easing time constant, in seconds of game time --
// the same law the bit heat and the plate light use.
//
// Two thirds of a second: long enough that the digits settle, short enough
// that raising the pace reads as immediate.
constexpr float EXC_RATE_SMOOTH_TAU_S = 0.66f;

// Hardness by depth: deeper ground is denser and more cohesive, so the same
// machine moves less of it. From the geotechnics in excavation-mechanics.md
// Part 1 section 8 -- bulk density climbs 1.30 to 1.92 g/cm3 over the first
// metre and cohesion rises with it.
constexpr float EXC_DEPTH_HARDNESS[] = { 1.0f, 0.85f, 0.7f, 0.5f };

// ---------------------------------------------------------------------------
// Automation
// ---------------------------------------------------------------------------
// What automation costs against a player making the same call, by level.
// Shaped like prospecting's AI_CONFIDENCE_PENALTY: a penalty that shrinks as
// the automation gets better, never reaching zero -- attention is always worth
// something.
//
// OFF carries no penalty because the player is the one choosing.
constexpr float EXC_AI_EFFICIENCY[] = { 1.00f, 0.85f, 0.92f, 0.97f };

// Highest automation level each module tier can run. Research is the intended
// long-term gate (docs/design/ai-automation/); tier stands in until it exists.
constexpr AiLevel EXC_AI_MAX_LEVEL_PER_TIER[] = {
    AiLevel::BASIC, AiLevel::BASIC, AiLevel::TRAINED, AiLevel::EXPERT
};

// How far TRAINED and above lean into uncertainty when scoring a spot: the
// score uses shown + this x halfWidth, so a wide unknown range is worth
// investigating rather than avoiding. At 0 the automation is risk-neutral; at
// 1 it assumes the best case. Between the two it explores without being
// reckless.
constexpr float EXC_AI_EXPLORE_BONUS = 0.55f;

// BASIC works at a steady fraction of the machine's ceiling. TRAINED and above
// scale pace with how well they understand the ground -- push where you know
// what you are getting, ease off where you do not.
constexpr float EXC_AI_BASIC_PACE = 0.60f;
constexpr float EXC_AI_PACE_FLOOR = 0.50f;

// A survey hint is only worth raising when resolving the uncertainty could
// move the best spot by at least this fraction.
constexpr float EXC_AI_SURVEY_HINT_THRESHOLD = 0.15f;

// The automation works a face until it is done, rather than re-picking the
// best spot every tick.
//
// A margin-based rule was tried first and does not work: as a spot depletes its
// score falls, so an untouched spot of equal richness wins the comparison long
// before the current one is empty. The digging then spreads across the whole
// lattice, every spot ends up slightly scratched, and nothing is ever worked
// out -- the advancing pit the design describes never appears. Measured over 20
// game days: zero spots exhausted out of 256.
//
// Abandoning a face only when it is spent also matches how the work actually
// goes: you do not move a machine because the next patch looks marginally
// better, you move it when there is nothing left to dig.
constexpr float EXC_AI_ABANDON_BELOW = 0.02f;
